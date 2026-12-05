package main

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"math"
	"net/http"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"
)

const (
	loginPath   = "/api/collections/users/auth-with-password"
	systemsPath = "/api/collections/systems/records?perPage=100&sort=name,id&fields=id,name,status,info,updated"
	networkPath = "/api/collections/network_monitors/records?perPage=100&sort=protocol,target,id"

	snapshotSchema   = 2
	maxResponseBytes = 4 << 20
	maxLegacyHosts   = 2
	maxDevices       = 30
	maxSnapshotBytes = 8192

	maxHostIDRunes    = 15
	maxHostNameRunes  = 23
	maxHostStatusRune = 9

	stateUp      = 0
	stateWarn    = 1
	stateDown    = 2
	stateUnknown = 3

	signalUnknown = 3
)

// Snapshot is the stable, read-only contract consumed by the display firmware.
// hosts remains capped at two entries for backward compatibility with v0.1.0.
type Snapshot struct {
	TS      int64          `json:"ts"`
	Fresh   bool           `json:"fresh"`
	Hosts   []Host         `json:"hosts"`
	Schema  int            `json:"schema"`
	Devices DevicesSummary `json:"devices"`
	Network NetworkSummary `json:"network"`
}

// Host is a display-friendly projection of a Beszel system record.
type Host struct {
	ID      string `json:"id"`
	Name    string `json:"name"`
	Status  string `json:"status"`
	CPU     int    `json:"cpu"`
	Mem     int    `json:"mem"`
	MemMB   int    `json:"mem_mb"`
	Disk    int    `json:"disk"`
	Temp    int    `json:"temp"`
	Updated int64  `json:"updated"`
	NetBPS  int64  `json:"-"`
}

type DevicesSummary struct {
	Total   int            `json:"total"`
	Online  int            `json:"online"`
	Warn    int            `json:"warn"`
	Offline int            `json:"offline"`
	Items   []DeviceSignal `json:"items"`
}

// DeviceSignal contains the compact values and identity required by the display.
type DeviceSignal struct {
	ID       string `json:"id"`
	Name     string `json:"name"`
	State    int    `json:"s"`
	Load     int    `json:"l"`
	RAM      int    `json:"r"`
	CPU      int    `json:"c"`
	NetBPS   int64  `json:"b"`
	LoadPct  int    `json:"lp"`
	RAMPct   int    `json:"rp"`
	RAMMB    int    `json:"rm"`
}

type NetworkSummary struct {
	ICMP []NetworkSignal `json:"icmp"`
	TCP  []NetworkSignal `json:"tcp"`
}

type NetworkSignal struct {
	Loss    float64 `json:"loss"`
	Latency int     `json:"latency"`
	OK      bool    `json:"ok"`
	Level   int     `json:"v"`
}

type apiSystemRecord struct {
	ID      json.RawMessage `json:"id"`
	Name    json.RawMessage `json:"name"`
	Status  json.RawMessage `json:"status"`
	Info    json.RawMessage `json:"info"`
	Updated json.RawMessage `json:"updated"`
}

type systemsResponse struct {
	Items []apiSystemRecord `json:"items"`
}

type apiNetworkMonitorRecord struct {
	Enabled  json.RawMessage `json:"enabled"`
	Protocol json.RawMessage `json:"protocol"`
	System   json.RawMessage `json:"system"`
	Res      json.RawMessage `json:"res"`
	Loss1h   json.RawMessage `json:"loss1h"`
}

type networkResponse struct {
	Items []apiNetworkMonitorRecord `json:"items"`
}

// Bridge authenticates to Beszel, keeps a small in-memory cache, and serves the
// public snapshot contract. The mutex also ensures only one upstream refresh
// (and therefore one possible re-login) runs at a time.
type Bridge struct {
	cfg    Config
	client *http.Client
	now    func() time.Time

	mu        sync.Mutex
	token     string
	snapshot  Snapshot
	cachedAt  time.Time
	hasCached bool
}

// NewBridge authenticates once at startup and returns a ready bridge.
func NewBridge(ctx context.Context, cfg Config, client *http.Client, now func() time.Time) (*Bridge, error) {
	normalized, err := normalizeBeszelURL(cfg.BeszelURL)
	if err != nil {
		return nil, err
	}
	cfg.BeszelURL = normalized

	if cfg.Identity == "" {
		return nil, fmt.Errorf("BESZEL_IDENTITY is required")
	}
	if cfg.Password == "" {
		return nil, fmt.Errorf("BESZEL_PASSWORD is required")
	}
	if cfg.CacheTTL < 0 {
		return nil, fmt.Errorf("CACHE_TTL must be greater than zero")
	}
	if cfg.CacheTTL == 0 {
		cfg.CacheTTL = defaultCacheTTL
	}
	if cfg.ListenAddr == "" {
		cfg.ListenAddr = defaultListenAddr
	}
	if client == nil {
		client = &http.Client{Timeout: 10 * time.Second}
	}
	if now == nil {
		now = time.Now
	}

	b := &Bridge{
		cfg:    cfg,
		client: client,
		now:    now,
	}
	if err := b.login(ctx); err != nil {
		return nil, fmt.Errorf("startup authentication failed: %w", err)
	}
	return b, nil
}

// Handler exposes only the two supported HTTP endpoints.
func (b *Bridge) Handler() http.Handler {
	mux := http.NewServeMux()
	mux.HandleFunc("GET /healthz", b.handleHealth)
	mux.HandleFunc("GET /v1/snapshot", b.handleSnapshot)
	return mux
}

func (b *Bridge) handleHealth(w http.ResponseWriter, r *http.Request) {
	snapshot := b.getSnapshot(r.Context())
	named, identified := 0, 0
	for _, item := range snapshot.Devices.Items {
		if item.Name != "" {
			named++
		}
		if item.ID != "" {
			identified++
		}
	}
	age := time.Since(time.Unix(snapshot.TS, 0)).Seconds()
	if age < 0 {
		age = 0
	}
	status := struct {
		Status           string  `json:"status"`
		Schema           int     `json:"schema"`
		Fresh            bool    `json:"fresh"`
		Devices          int     `json:"devices"`
		NamedDevices     int     `json:"named_devices"`
		IdentifiedDevices int    `json:"identified_devices"`
		LegacyHosts      int     `json:"legacy_hosts"`
		ICMPMonitors     int     `json:"icmp_monitors"`
		TCPMonitors      int     `json:"tcp_monitors"`
		SnapshotAge      float64 `json:"snapshot_age_seconds"`
	}{
		Status: "ok", Schema: snapshot.Schema, Fresh: snapshot.Fresh,
		Devices: snapshot.Devices.Total, NamedDevices: named, IdentifiedDevices: identified,
		LegacyHosts: len(snapshot.Hosts), ICMPMonitors: len(snapshot.Network.ICMP),
		TCPMonitors: len(snapshot.Network.TCP), SnapshotAge: age,
	}
	w.Header().Set("Content-Type", "application/json; charset=utf-8")
	w.Header().Set("Cache-Control", "no-store")
	if err := json.NewEncoder(w).Encode(status); err != nil {
		return
	}
}

func (b *Bridge) handleSnapshot(w http.ResponseWriter, r *http.Request) {
	snapshot := b.getSnapshot(r.Context())
	body, err := json.Marshal(snapshot)
	if err != nil {
		http.Error(w, "snapshot encoding failed", http.StatusInternalServerError)
		return
	}
	if len(body)+1 > maxSnapshotBytes {
		http.Error(w, "snapshot exceeds firmware contract", http.StatusInternalServerError)
		return
	}
	body = append(body, '\n')
	w.Header().Set("Content-Type", "application/json; charset=utf-8")
	w.Header().Set("Cache-Control", "no-store")
	w.Header().Set("Content-Length", strconv.Itoa(len(body)))
	w.WriteHeader(http.StatusOK)
	_, _ = w.Write(body)
}

func (b *Bridge) getSnapshot(ctx context.Context) Snapshot {
	b.mu.Lock()
	defer b.mu.Unlock()

	now := b.now()
	if b.hasCached && now.Sub(b.cachedAt) < b.cfg.CacheTTL {
		return b.snapshot
	}

	hosts, network, err := b.fetchSnapshotData(ctx)
	result := newEmptySnapshot(now.Unix(), err == nil)
	if err == nil {
		result.Hosts = legacyHosts(hosts)
		result.Devices = summarizeDevices(hosts)
		result.Network = network
	} else if b.hasCached {
		result = b.snapshot
		result.TS = now.Unix()
		result.Fresh = false
		result.Schema = snapshotSchema
		ensureSnapshotSlices(&result)
	}

	b.snapshot = result
	b.cachedAt = now
	b.hasCached = true
	return result
}

func newEmptySnapshot(ts int64, fresh bool) Snapshot {
	return Snapshot{
		TS:     ts,
		Fresh:  fresh,
		Hosts:  make([]Host, 0),
		Schema: snapshotSchema,
		Devices: DevicesSummary{
			Items: make([]DeviceSignal, 0),
		},
		Network: NetworkSummary{
			ICMP: make([]NetworkSignal, 0),
			TCP:  make([]NetworkSignal, 0),
		},
	}
}

func ensureSnapshotSlices(snapshot *Snapshot) {
	if snapshot.Hosts == nil {
		snapshot.Hosts = make([]Host, 0)
	}
	if snapshot.Devices.Items == nil {
		snapshot.Devices.Items = make([]DeviceSignal, 0)
	}
	if snapshot.Network.ICMP == nil {
		snapshot.Network.ICMP = make([]NetworkSignal, 0)
	}
	if snapshot.Network.TCP == nil {
		snapshot.Network.TCP = make([]NetworkSignal, 0)
	}
}

func (b *Bridge) fetchSnapshotData(ctx context.Context) ([]Host, NetworkSummary, error) {
	hosts, err := b.fetchSystems(ctx)
	if err != nil {
		return nil, NetworkSummary{}, err
	}
	states := make(map[string]int, len(hosts))
	for _, host := range hosts {
		states[host.ID] = stateCode(host.Status)
	}
	network, err := b.fetchNetworkMonitors(ctx, states)
	if err != nil {
		return nil, NetworkSummary{}, err
	}
	return hosts, network, nil
}

func (b *Bridge) login(ctx context.Context) error {
	payload, err := json.Marshal(map[string]string{
		"identity": b.cfg.Identity,
		"password": b.cfg.Password,
	})
	if err != nil {
		return fmt.Errorf("encode login request: %w", err)
	}

	req, err := http.NewRequestWithContext(ctx, http.MethodPost, b.cfg.BeszelURL+loginPath, bytes.NewReader(payload))
	if err != nil {
		return fmt.Errorf("create login request: %w", err)
	}
	req.Header.Set("Content-Type", "application/json")
	req.Header.Set("Accept", "application/json")

	resp, err := b.client.Do(req)
	if err != nil {
		return fmt.Errorf("login request failed: %w", err)
	}
	defer resp.Body.Close()

	if resp.StatusCode < http.StatusOK || resp.StatusCode >= http.StatusMultipleChoices {
		return fmt.Errorf("login returned HTTP %d", resp.StatusCode)
	}

	body, err := readLimited(resp.Body)
	if err != nil {
		return fmt.Errorf("read login response: %w", err)
	}
	var auth struct {
		Token string `json:"token"`
	}
	if err := json.Unmarshal(body, &auth); err != nil {
		return fmt.Errorf("decode login response: %w", err)
	}
	if auth.Token == "" {
		return errors.New("login response did not contain a token")
	}

	b.token = auth.Token
	return nil
}

func (b *Bridge) fetchAuthorized(ctx context.Context, path, label string) ([]byte, error) {
	for attempt := 0; attempt < 2; attempt++ {
		req, err := http.NewRequestWithContext(ctx, http.MethodGet, b.cfg.BeszelURL+path, nil)
		if err != nil {
			return nil, fmt.Errorf("create %s request: %w", label, err)
		}
		req.Header.Set("Accept", "application/json")
		req.Header.Set("Authorization", "Bearer "+b.token)

		resp, err := b.client.Do(req)
		if err != nil {
			return nil, fmt.Errorf("%s request failed: %w", label, err)
		}

		body, readErr := readLimited(resp.Body)
		resp.Body.Close()
		if readErr != nil {
			return nil, fmt.Errorf("read %s response: %w", label, readErr)
		}

		if resp.StatusCode == http.StatusUnauthorized {
			if attempt == 1 {
				return nil, fmt.Errorf("%s API remained unauthorized after one re-login", label)
			}
			if err := b.login(ctx); err != nil {
				return nil, fmt.Errorf("re-login failed: %w", err)
			}
			continue
		}
		if resp.StatusCode < http.StatusOK || resp.StatusCode >= http.StatusMultipleChoices {
			return nil, fmt.Errorf("%s API returned HTTP %d", label, resp.StatusCode)
		}
		return body, nil
	}

	return nil, fmt.Errorf("%s request retry loop exhausted", label)
}

func (b *Bridge) fetchSystems(ctx context.Context) ([]Host, error) {
	body, err := b.fetchAuthorized(ctx, systemsPath, "systems")
	if err != nil {
		return nil, err
	}
	return parseSystems(body)
}

func (b *Bridge) fetchNetworkMonitors(ctx context.Context, states map[string]int) (NetworkSummary, error) {
	body, err := b.fetchAuthorized(ctx, networkPath, "network monitors")
	if err != nil {
		return NetworkSummary{}, err
	}
	return parseNetworkMonitors(body, states)
}

func readLimited(r io.Reader) ([]byte, error) {
	return io.ReadAll(io.LimitReader(r, maxResponseBytes))
}

func parseSystems(body []byte) ([]Host, error) {
	var payload systemsResponse
	if err := json.Unmarshal(body, &payload); err != nil {
		return nil, fmt.Errorf("decode systems response: %w", err)
	}

	hosts := make([]Host, 0, minInt(len(payload.Items), maxDevices))
	for _, item := range payload.Items {
		if len(hosts) >= maxDevices {
			break
		}
		info := decodeInfo(item.Info)
		hosts = append(hosts, Host{
			ID:      truncateRunes(textValue(item.ID), maxHostIDRunes),
			Name:    truncateRunes(textValue(item.Name), maxHostNameRunes),
			Status:  truncateRunes(textValue(item.Status), maxHostStatusRune),
			CPU:     metricValue(info, "cpu"),
			Mem:     metricValue(info, "mp"),
			MemMB:   metricValue(info, "m"),
			Disk:    metricValue(info, "dp"),
			Temp:    metricValue(info, "dt"),
			Updated: timestampValue(item.Updated),
			NetBPS:  bandwidthValue(info),
		})
	}
	return hosts, nil
}

func parseNetworkMonitors(body []byte, states map[string]int) (NetworkSummary, error) {
	var payload networkResponse
	if err := json.Unmarshal(body, &payload); err != nil {
		return NetworkSummary{}, fmt.Errorf("decode network monitors response: %w", err)
	}

	summary := NetworkSummary{
		ICMP: make([]NetworkSignal, 0),
		TCP:  make([]NetworkSignal, 0),
	}
	for _, item := range payload.Items {
		protocol := strings.ToLower(strings.TrimSpace(textValue(item.Protocol)))
		if protocol != "icmp" && protocol != "tcp" {
			continue
		}

		loss, lossOK := numberValue(item.Loss1h)
		if !lossOK || loss < 0 || loss > 100 {
			loss = -1
		}

		latency := -1
		res, resOK := numberValue(item.Res)
		if resOK && res >= 0 {
			latency = int(math.Round(res / 1000))
		}

		// Beszel treats a record with neither a response nor packet loss as having no result yet.
		available := res > 0 || loss > 0
		enabled := boolValue(item.Enabled)
		system := textValue(item.System)
		status, known := states[system]
		muted := !enabled || (system != "" && (!known || status != stateUp))
		signal := NetworkSignal{
			Loss:    loss,
			Latency: latency,
			OK:      enabled && available,
			Level:   monitorLevel(protocol, muted, res, loss),
		}
		if protocol == "icmp" {
			summary.ICMP = append(summary.ICMP, signal)
		} else {
			summary.TCP = append(summary.TCP, signal)
		}
	}
	return summary, nil
}

func monitorLevel(protocol string, muted bool, micros, loss float64) int {
	if muted || (micros <= 0 && loss <= 0) {
		return signalUnknown
	}
	warn, critical := 100_000.0, 500_000.0 // Beszel ICMP thresholds in microseconds
	if protocol == "tcp" {
		warn, critical = 500_000, 2_000_000
	}
	switch {
	case loss > 20 || micros > critical:
		return 2
	case loss > 0 || micros > warn:
		return 1
	case micros > 0 && loss == 0:
		return 0
	default:
		return signalUnknown
	}
}

func legacyHosts(hosts []Host) []Host {
	limit := minInt(len(hosts), maxLegacyHosts)
	out := make([]Host, limit)
	copy(out, hosts[:limit])
	return out
}

func summarizeDevices(hosts []Host) DevicesSummary {
	ordered := append([]Host(nil), hosts...)
	sort.SliceStable(ordered, func(i, j int) bool {
		left, right := ordered[i], ordered[j]
		leftName, rightName := strings.ToLower(left.Name), strings.ToLower(right.Name)
		if leftName != rightName {
			return leftName < rightName
		}
		if left.Name != right.Name {
			return left.Name < right.Name
		}
		return left.ID < right.ID
	})

	summary := DevicesSummary{
		Total: len(ordered),
		Items: make([]DeviceSignal, 0, len(ordered)),
	}
	for _, host := range ordered {
		state := stateCode(host.Status)
		switch state {
		case stateUp:
			summary.Online++
		case stateWarn:
			summary.Warn++
		default:
			summary.Offline++
		}
		summary.Items = append(summary.Items, DeviceSignal{
			ID:     host.ID,
			Name:   host.Name,
			State:  state,
			Load:    loadSignal(loadValue(host)),
			RAM:     thresholdSignal(host.Mem),
			CPU:     host.CPU,
			NetBPS:  host.NetBPS,
			LoadPct: loadValue(host),
			RAMPct:  host.Mem,
			RAMMB:   host.MemMB,
		})
	}
	return summary
}

func stateCode(status string) int {
	switch strings.ToLower(strings.TrimSpace(status)) {
	case "up", "online":
		return stateUp
	case "pending", "warn", "warning", "degraded":
		return stateWarn
	case "down", "offline":
		return stateDown
	default:
		return stateUnknown
	}
}

func loadValue(host Host) int {
	maxValue := -1
	for _, value := range []int{host.CPU, host.Mem, host.Disk} {
		if value >= 0 && value > maxValue {
			maxValue = value
		}
	}
	return maxValue
}

func loadSignal(value int) int {
	if value < 0 {
		return signalUnknown
	}
	switch {
	case value < 80:
		return 0
	case value < 90:
		return 1
	default:
		return 2
	}
}

func thresholdSignal(value int) int {
	if value < 0 {
		return signalUnknown
	}
	switch {
	case value < 65:
		return 0
	case value < 90:
		return 1
	default:
		return 2
	}
}

func minInt(a, b int) int {
	if a < b {
		return a
	}
	return b
}

func truncateRunes(value string, limit int) string {
	if limit <= 0 {
		return ""
	}
	runes := []rune(value)
	if len(runes) <= limit {
		return value
	}
	return string(runes[:limit])
}

func decodeInfo(raw json.RawMessage) map[string]json.RawMessage {
	if isNull(raw) {
		return nil
	}
	var info map[string]json.RawMessage
	if err := json.Unmarshal(raw, &info); err == nil {
		return info
	}

	// Be liberal if an older/custom Beszel build serialized the object as a JSON string.
	var encoded string
	if err := json.Unmarshal(raw, &encoded); err == nil && encoded != "" {
		if err := json.Unmarshal([]byte(encoded), &info); err == nil {
			return info
		}
	}
	return nil
}

func metricValue(info map[string]json.RawMessage, key string) int {
	raw, ok := info[key]
	if !ok {
		return -1
	}
	value, ok := numberValue(raw)
	if !ok {
		return -1
	}
	return int(math.Round(value))
}

func bandwidthValue(info map[string]json.RawMessage) int64 {
	value, ok := numberValue(info["bb"])
	if !ok || value < 0 || value > math.MaxUint32 {
		return -1
	}
	return int64(math.Round(value))
}

func numberValue(raw json.RawMessage) (float64, bool) {
	trimmed := bytes.TrimSpace(raw)
	if len(trimmed) == 0 || bytes.Equal(trimmed, []byte("null")) {
		return 0, false
	}

	var value float64
	if err := json.Unmarshal(trimmed, &value); err != nil {
		var encoded string
		if err := json.Unmarshal(trimmed, &encoded); err != nil {
			return 0, false
		}
		parsed, err := strconv.ParseFloat(strings.TrimSpace(encoded), 64)
		if err != nil {
			return 0, false
		}
		value = parsed
	}
	if math.IsNaN(value) || math.IsInf(value, 0) {
		return 0, false
	}
	return value, true
}

func boolValue(raw json.RawMessage) bool {
	trimmed := bytes.TrimSpace(raw)
	if len(trimmed) == 0 || bytes.Equal(trimmed, []byte("null")) {
		return false
	}

	var value bool
	if err := json.Unmarshal(trimmed, &value); err == nil {
		return value
	}
	var encoded string
	if err := json.Unmarshal(trimmed, &encoded); err == nil {
		switch strings.ToLower(strings.TrimSpace(encoded)) {
		case "1", "true", "yes", "on":
			return true
		default:
			return false
		}
	}
	var number float64
	if err := json.Unmarshal(trimmed, &number); err == nil {
		return number != 0
	}
	return false
}

func textValue(raw json.RawMessage) string {
	trimmed := bytes.TrimSpace(raw)
	if len(trimmed) == 0 || bytes.Equal(trimmed, []byte("null")) {
		return ""
	}

	var value string
	if err := json.Unmarshal(trimmed, &value); err == nil {
		return value
	}
	var number json.Number
	if err := json.Unmarshal(trimmed, &number); err == nil {
		return number.String()
	}
	var boolean bool
	if err := json.Unmarshal(trimmed, &boolean); err == nil {
		return strconv.FormatBool(boolean)
	}
	return ""
}

func timestampValue(raw json.RawMessage) int64 {
	trimmed := bytes.TrimSpace(raw)
	if len(trimmed) == 0 || bytes.Equal(trimmed, []byte("null")) {
		return 0
	}

	var text string
	if err := json.Unmarshal(trimmed, &text); err == nil {
		text = strings.TrimSpace(text)
		if text == "" {
			return 0
		}
		for _, layout := range []string{
			time.RFC3339Nano,
			"2006-01-02 15:04:05.000Z07:00",
			"2006-01-02 15:04:05Z07:00",
		} {
			if parsed, err := time.Parse(layout, text); err == nil {
				return parsed.Unix()
			}
		}
		if parsed, err := strconv.ParseFloat(text, 64); err == nil {
			return numericTimestamp(parsed)
		}
		return 0
	}

	var value float64
	if err := json.Unmarshal(trimmed, &value); err == nil {
		return numericTimestamp(value)
	}
	return 0
}

func numericTimestamp(value float64) int64 {
	if math.IsNaN(value) || math.IsInf(value, 0) || value <= 0 {
		return 0
	}
	// PocketBase may expose millisecond epoch values in custom schemas.
	if value > 1e12 {
		value = value / 1000
	}
	return int64(value)
}

func isNull(raw json.RawMessage) bool {
	trimmed := bytes.TrimSpace(raw)
	return len(trimmed) == 0 || bytes.Equal(trimmed, []byte("null"))
}
