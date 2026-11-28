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
	"strconv"
	"strings"
	"sync"
	"time"
)

const (
	loginPath         = "/api/collections/users/auth-with-password"
	systemsPath       = "/api/collections/systems/records?perPage=50&sort=name&fields=id,name,status,info,updated"
	maxResponseBytes  = 4 << 20
	maxHosts          = 2
	maxSnapshotBytes  = 2048
	maxHostIDRunes    = 15
	maxHostNameRunes  = 23
	maxHostStatusRune = 9
)

// Snapshot is the stable, read-only contract consumed by the display firmware.
type Snapshot struct {
	TS    int64  `json:"ts"`
	Fresh bool   `json:"fresh"`
	Hosts []Host `json:"hosts"`
}

// Host is a display-friendly projection of a Beszel system record.
type Host struct {
	ID      string `json:"id"`
	Name    string `json:"name"`
	Status  string `json:"status"`
	CPU     int    `json:"cpu"`
	Mem     int    `json:"mem"`
	Disk    int    `json:"disk"`
	Temp    int    `json:"temp"`
	Updated int64  `json:"updated"`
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

func (b *Bridge) handleHealth(w http.ResponseWriter, _ *http.Request) {
	w.Header().Set("Content-Type", "application/json; charset=utf-8")
	w.Header().Set("Cache-Control", "no-store")
	w.WriteHeader(http.StatusOK)
	_, _ = io.WriteString(w, "{\"status\":\"ok\"}\n")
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

	hosts, err := b.fetchSystems(ctx)
	result := Snapshot{
		TS:    now.Unix(),
		Fresh: err == nil,
		Hosts: hosts,
	}
	if err != nil {
		if b.hasCached {
			result.Hosts = b.snapshot.Hosts
		}
	}
	if result.Hosts == nil {
		result.Hosts = make([]Host, 0)
	}

	b.snapshot = result
	b.cachedAt = now
	b.hasCached = true
	return result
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

func (b *Bridge) fetchSystems(ctx context.Context) ([]Host, error) {
	for attempt := 0; attempt < 2; attempt++ {
		req, err := http.NewRequestWithContext(ctx, http.MethodGet, b.cfg.BeszelURL+systemsPath, nil)
		if err != nil {
			return nil, fmt.Errorf("create systems request: %w", err)
		}
		req.Header.Set("Accept", "application/json")
		req.Header.Set("Authorization", "Bearer "+b.token)

		resp, err := b.client.Do(req)
		if err != nil {
			return nil, fmt.Errorf("systems request failed: %w", err)
		}

		body, readErr := readLimited(resp.Body)
		resp.Body.Close()
		if readErr != nil {
			return nil, fmt.Errorf("read systems response: %w", readErr)
		}

		if resp.StatusCode == http.StatusUnauthorized {
			if attempt == 1 {
				return nil, errors.New("systems API remained unauthorized after one re-login")
			}
			if err := b.login(ctx); err != nil {
				return nil, fmt.Errorf("re-login failed: %w", err)
			}
			continue
		}
		if resp.StatusCode < http.StatusOK || resp.StatusCode >= http.StatusMultipleChoices {
			return nil, fmt.Errorf("systems API returned HTTP %d", resp.StatusCode)
		}

		hosts, err := parseSystems(body)
		if err != nil {
			return nil, err
		}
		return hosts, nil
	}

	return nil, errors.New("systems request retry loop exhausted")
}

func readLimited(r io.Reader) ([]byte, error) {
	return io.ReadAll(io.LimitReader(r, maxResponseBytes))
}

func parseSystems(body []byte) ([]Host, error) {
	var payload systemsResponse
	if err := json.Unmarshal(body, &payload); err != nil {
		return nil, fmt.Errorf("decode systems response: %w", err)
	}

	hosts := make([]Host, 0, minInt(len(payload.Items), maxHosts))
	for _, item := range payload.Items {
		if len(hosts) >= maxHosts {
			break
		}
		info := decodeInfo(item.Info)
		hosts = append(hosts, Host{
			ID:      truncateRunes(textValue(item.ID), maxHostIDRunes),
			Name:    truncateRunes(textValue(item.Name), maxHostNameRunes),
			Status:  truncateRunes(textValue(item.Status), maxHostStatusRune),
			CPU:     metricValue(info, "cpu"),
			Mem:     metricValue(info, "mp"),
			Disk:    metricValue(info, "dp"),
			Temp:    metricValue(info, "dt"),
			Updated: timestampValue(item.Updated),
		})
	}
	return hosts, nil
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
	if !ok || isNull(raw) {
		return -1
	}

	var value float64
	if err := json.Unmarshal(raw, &value); err != nil {
		var encoded string
		if err := json.Unmarshal(raw, &encoded); err != nil {
			return -1
		}
		parsed, err := strconv.ParseFloat(strings.TrimSpace(encoded), 64)
		if err != nil {
			return -1
		}
		value = parsed
	}
	if math.IsNaN(value) || math.IsInf(value, 0) {
		return -1
	}
	return int(math.Round(value))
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
