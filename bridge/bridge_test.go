package main

import (
	"context"
	"encoding/json"
	"io"
	"math"
	"net/http"
	"net/http/httptest"
	"strings"
	"sync"
	"testing"
	"time"
)

type testClock struct {
	now time.Time
}

func (c *testClock) Now() time.Time {
	return c.now
}

func (c *testClock) Advance(d time.Duration) {
	c.now = c.now.Add(d)
}

type testReply struct {
	status int
	body   string
}

type upstreamFixture struct {
	mu sync.Mutex

	loginCount   int
	systemsCount int
	networkCount int
	systems      []testReply
	network      []testReply
}

func (u *upstreamFixture) handler(w http.ResponseWriter, r *http.Request) {
	switch r.URL.Path {
	case loginPath:
		u.mu.Lock()
		u.loginCount++
		u.mu.Unlock()

		if r.Method != http.MethodPost {
			http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
			return
		}
		var login struct {
			Identity string
			Password string
		}
		if err := json.NewDecoder(r.Body).Decode(&login); err != nil || login.Identity == "" || login.Password == "" {
			http.Error(w, "bad login", http.StatusBadRequest)
			return
		}
		w.Header().Set("Content-Type", "application/json")
		_, _ = io.WriteString(w, "{\"token\":\"test-token\"}")

	case "/api/collections/systems/records":
		if r.URL.RawQuery != "perPage=100&sort=name,id&fields=id,name,status,info,updated" {
			http.Error(w, "unexpected query", http.StatusBadRequest)
			return
		}
		if r.Header.Get("Authorization") != "Bearer test-token" {
			http.Error(w, "unauthorized", http.StatusUnauthorized)
			return
		}

		u.mu.Lock()
		reply := nextReplyLocked(&u.systemsCount, u.systems)
		u.mu.Unlock()
		writeTestReply(w, reply)

	case "/api/collections/network_monitors/records":
		if r.URL.RawQuery != "perPage=100&sort=protocol,target,id" {
			http.Error(w, "unexpected query", http.StatusBadRequest)
			return
		}
		if r.Header.Get("Authorization") != "Bearer test-token" {
			http.Error(w, "unauthorized", http.StatusUnauthorized)
			return
		}

		u.mu.Lock()
		reply := nextReplyLocked(&u.networkCount, u.network)
		u.mu.Unlock()
		writeTestReply(w, reply)

	default:
		http.NotFound(w, r)
	}
}

func nextReplyLocked(count *int, replies []testReply) testReply {
	index := *count
	*count = *count + 1
	if len(replies) == 0 {
		return testReply{status: http.StatusInternalServerError, body: "{}"}
	}
	if index >= len(replies) {
		index = len(replies) - 1
	}
	return replies[index]
}

func writeTestReply(w http.ResponseWriter, reply testReply) {
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(reply.status)
	_, _ = io.WriteString(w, reply.body)
}

func newUpstreamFixture(t *testing.T, systemsReplies ...testReply) (*upstreamFixture, *httptest.Server) {
	t.Helper()
	fixture := &upstreamFixture{
		systems: systemsReplies,
		network: []testReply{{status: http.StatusOK, body: "{\"items\":[]}"}},
	}
	server := httptest.NewServer(http.HandlerFunc(fixture.handler))
	t.Cleanup(server.Close)
	return fixture, server
}

func (u *upstreamFixture) setNetworkReplies(replies ...testReply) {
	u.mu.Lock()
	defer u.mu.Unlock()
	u.network = replies
	u.networkCount = 0
}

func newTestBridge(t *testing.T, serverURL string, clock *testClock) *Bridge {
	t.Helper()
	bridge, err := NewBridge(context.Background(), Config{
		BeszelURL:  serverURL,
		Identity:   "readonly@example.invalid",
		Password:   "test-password",
		ListenAddr: ":8092",
		CacheTTL:   20 * time.Second,
	}, &http.Client{Timeout: 2 * time.Second}, clock.Now)
	if err != nil {
		t.Fatalf("NewBridge() error = %v", err)
	}
	return bridge
}

func TestSnapshotFieldConversionAndHTTPContract(t *testing.T) {
	const updated = "2026-11-28T11:59:00Z"
	body := "{\"items\":[" +
		"{\"id\":\"router\",\"name\":\"Router\",\"status\":\"up\",\"updated\":\"" + updated + "\",\"info\":{\"cpu\":12.6,\"mp\":34.4,\"dp\":50.5,\"dt\":70.5,\"bb\":150000}}," +
		"{\"id\":\"nas\",\"name\":\"NAS\",\"status\":\"down\",\"info\":{\"cpu\":\"2.4\"},\"updated\":1764331200000}" +
		"]}"

	_, upstream := newUpstreamFixture(t, testReply{status: http.StatusOK, body: body})
	clock := &testClock{now: time.Date(2026, 11, 28, 12, 0, 0, 0, time.UTC)}
	bridge := newTestBridge(t, upstream.URL, clock)

	front := httptest.NewServer(bridge.Handler())
	defer front.Close()

	resp, err := http.Get(front.URL + "/v1/snapshot")
	if err != nil {
		t.Fatalf("GET /v1/snapshot error = %v", err)
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusOK {
		t.Fatalf("GET /v1/snapshot status = %d", resp.StatusCode)
	}

	raw, err := io.ReadAll(resp.Body)
	if err != nil {
		t.Fatalf("read snapshot error = %v", err)
	}
	if resp.ContentLength <= 0 || resp.ContentLength != int64(len(raw)) {
		t.Fatalf("snapshot content length = %d, body bytes = %d", resp.ContentLength, len(raw))
	}
	if strings.Contains(string(raw), "test-password") || strings.Contains(string(raw), "test-token") {
		t.Fatalf("snapshot response leaked credentials or token: %s", raw)
	}
	var got Snapshot
	if err := json.Unmarshal(raw, &got); err != nil {
		t.Fatalf("decode snapshot error = %v", err)
	}

	if got.TS != clock.now.Unix() {
		t.Errorf("ts = %d, want %d", got.TS, clock.now.Unix())
	}
	if !got.Fresh {
		t.Error("fresh = false, want true")
	}
	if got.Schema != 2 {
		t.Errorf("schema = %d, want 2", got.Schema)
	}
	if len(got.Hosts) != 2 {
		t.Fatalf("len(hosts) = %d, want 2", len(got.Hosts))
	}

	first := got.Hosts[0]
	if first.ID != "router" || first.Name != "Router" || first.Status != "up" {
		t.Errorf("first host identity = %+v", first)
	}
	if first.CPU != 13 || first.Mem != 34 || first.Disk != 51 || first.Temp != 71 {
		t.Errorf("first metrics = cpu:%d mem:%d disk:%d temp:%d, want 13/34/51/71", first.CPU, first.Mem, first.Disk, first.Temp)
	}
	wantUpdated, err := time.Parse(time.RFC3339, updated)
	if err != nil {
		t.Fatal(err)
	}
	if first.Updated != wantUpdated.Unix() {
		t.Errorf("first updated = %d, want %d", first.Updated, wantUpdated.Unix())
	}

	second := got.Hosts[1]
	if second.CPU != 2 || second.Mem != -1 || second.Disk != -1 || second.Temp != -1 {
		t.Errorf("second metrics = cpu:%d mem:%d disk:%d temp:%d, want 2/-1/-1/-1", second.CPU, second.Mem, second.Disk, second.Temp)
	}
	if second.Updated != 1764331200 {
		t.Errorf("second updated = %d, want 1764331200", second.Updated)
	}

	if got.Devices.Total != 2 || got.Devices.Online != 1 || got.Devices.Warn != 0 || got.Devices.Offline != 1 {
		t.Errorf("devices summary = %+v", got.Devices)
	}
	if len(got.Devices.Items) != 2 {
		t.Fatalf("device items = %d, want 2", len(got.Devices.Items))
	}
	if got.Devices.Items[0].State != stateDown || got.Devices.Items[1].State != stateUp {
		t.Errorf("device ordering = %+v, want NAS before Router", got.Devices.Items)
	}
	if got.Devices.Items[0].NetBPS != -1 || got.Devices.Items[1].NetBPS != 150000 || got.Devices.Items[1].CPU != 13 {
		t.Errorf("device metrics = %+v", got.Devices.Items)
	}
	if got.Network.ICMP == nil || got.Network.TCP == nil {
		t.Error("network arrays must be non-nil")
	}
}

func TestSevenDeviceSummaryAndLegacyHostLimit(t *testing.T) {
	body := `{"items":[
		{"id":"alpha","name":"alpha","status":"up","info":{"cpu":10,"mp":20,"dp":30},"updated":1},
		{"id":"bravo","name":"bravo","status":"pending","info":{"cpu":65,"mp":55,"dp":40},"updated":1},
		{"id":"charlie","name":"charlie","status":"down","updated":1},
		{"id":"delta","name":"delta","status":"paused","updated":1},
		{"id":"echo","name":"echo","status":"up","info":{"cpu":95,"mp":85,"dp":70},"updated":1},
		{"id":"foxtrot","name":"foxtrot","status":"up","info":{"cpu":35,"mp":70,"dp":45},"updated":1},
		{"id":"golf","name":"golf","status":"up","info":{"cpu":15,"mp":20,"dp":35},"updated":1}
	]}`
	fixture, upstream := newUpstreamFixture(t, testReply{status: http.StatusOK, body: body})
	fixture.setNetworkReplies(testReply{status: http.StatusOK, body: `{"items":[]}`})
	clock := &testClock{now: time.Date(2026, 11, 28, 12, 0, 0, 0, time.UTC)}
	bridge := newTestBridge(t, upstream.URL, clock)

	snapshot := bridge.getSnapshot(context.Background())
	if !snapshot.Fresh {
		t.Fatal("fresh = false, want true")
	}
	if len(snapshot.Hosts) != maxLegacyHosts {
		t.Fatalf("legacy hosts = %d, want %d", len(snapshot.Hosts), maxLegacyHosts)
	}
	if snapshot.Hosts[0].Name != "alpha" || snapshot.Hosts[1].Name != "bravo" {
		t.Fatalf("legacy hosts = %+v, want first two systems by name", snapshot.Hosts)
	}
	if snapshot.Devices.Total != 7 || snapshot.Devices.Online != 4 || snapshot.Devices.Warn != 1 || snapshot.Devices.Offline != 2 {
		t.Fatalf("devices summary = %+v", snapshot.Devices)
	}

	wantStates := []int{stateUp, stateWarn, stateDown, stateUnknown, stateUp, stateUp, stateUp}
	wantLoads := []int{0, 0, signalUnknown, signalUnknown, 2, 0, 0}
	wantRAM := []int{0, 0, signalUnknown, signalUnknown, 1, 1, 0}
	if len(snapshot.Devices.Items) != 7 {
		t.Fatalf("device items = %d, want 7", len(snapshot.Devices.Items))
	}
	if snapshot.Devices.Items[6].ID != "golf" || snapshot.Devices.Items[6].Name != "golf" {
		t.Fatalf("device identity = %+v, want id/name golf", snapshot.Devices.Items[6])
	}
	for i, item := range snapshot.Devices.Items {
		if item.State != wantStates[i] || item.Load != wantLoads[i] || item.RAM != wantRAM[i] {
			t.Errorf("item[%d] = %+v, want s=%d l=%d r=%d", i, item, wantStates[i], wantLoads[i], wantRAM[i])
		}
	}
}

func TestLoadThresholdBoundaries(t *testing.T) {
	for _, test := range []struct {
		value int
		want  int
	}{
		{79, 0}, {80, 1}, {89, 1}, {90, 2}, {-1, signalUnknown},
	} {
		if got := loadSignal(test.value); got != test.want {
			t.Errorf("loadSignal(%d) = %d, want %d", test.value, got, test.want)
		}
	}
}

func TestNetworkGroupingAndMissingFields(t *testing.T) {
	systems := `{"items":[{"id":"one","name":"one","status":"up","info":{"cpu":1,"mp":2,"dp":3},"updated":1}]}`
	network := `{"items":[
		{"protocol":"icmp","target":"z.example","system":"one","enabled":true,"res":12345,"loss1h":0.4},
		{"protocol":"tcp","target":"a.example","enabled":true,"res":500,"loss1h":0},
		{"protocol":"icmp","target":"y.example","enabled":false,"res":8000,"loss1h":0},
		{"protocol":"icmp","target":"x.example","enabled":true},
		{"protocol":"dns","target":"ignored.example","enabled":true,"res":9000,"loss1h":0},
		{"protocol":"tcp","target":"b.example","enabled":true,"res":0,"loss1h":100}
	]}`
	fixture, upstream := newUpstreamFixture(t, testReply{status: http.StatusOK, body: systems})
	fixture.setNetworkReplies(testReply{status: http.StatusOK, body: network})
	clock := &testClock{now: time.Date(2026, 11, 28, 12, 0, 0, 0, time.UTC)}
	bridge := newTestBridge(t, upstream.URL, clock)

	snapshot := bridge.getSnapshot(context.Background())
	if !snapshot.Fresh {
		t.Fatal("fresh = false, want true")
	}
	if len(snapshot.Network.ICMP) != 3 {
		t.Fatalf("icmp items = %d, want 3", len(snapshot.Network.ICMP))
	}
	if len(snapshot.Network.TCP) != 2 {
		t.Fatalf("tcp items = %d, want 2", len(snapshot.Network.TCP))
	}

	first := snapshot.Network.ICMP[0]
	if math.Abs(first.Loss-0.4) > 0.0001 || first.Latency != 12 || !first.OK || first.Level != 1 {
		t.Errorf("first icmp = %+v, want loss 0.4 latency 12 ok true", first)
	}
	second := snapshot.Network.ICMP[1]
	if second.Loss != 0 || second.Latency != 8 || second.OK || second.Level != signalUnknown {
		t.Errorf("second icmp = %+v, want loss 0 latency 8 ok false", second)
	}
	third := snapshot.Network.ICMP[2]
	if third.Loss != -1 || third.Latency != -1 || third.OK || third.Level != signalUnknown {
		t.Errorf("third icmp = %+v, want missing values -1/-1 ok false", third)
	}

	firstTCP := snapshot.Network.TCP[0]
	if firstTCP.Loss != 0 || firstTCP.Latency != 1 || !firstTCP.OK || firstTCP.Level != 0 {
		t.Errorf("first tcp = %+v, want loss 0 latency 1 ok true", firstTCP)
	}
	secondTCP := snapshot.Network.TCP[1]
	if secondTCP.Loss != 100 || secondTCP.Latency != 0 || !secondTCP.OK || secondTCP.Level != 2 {
		t.Errorf("second tcp = %+v, want loss 100 latency 0 ok true", secondTCP)
	}
}

func TestMonitorSeverityUsesBeszelThresholds(t *testing.T) {
	tests := []struct {
		protocol     string
		muted        bool
		micros, loss float64
		want         int
	}{
		{"icmp", false, 100000, 0, 0},
		{"icmp", false, 100001, 0, 1},
		{"icmp", false, 500001, 0, 2},
		{"tcp", false, 500000, 0, 0},
		{"tcp", false, 500001, 0, 1},
		{"tcp", false, 2000001, 0, 2},
		{"tcp", false, 10, 20, 1},
		{"tcp", false, 10, 20.01, 2},
		{"tcp", false, 0, 0, signalUnknown},
		{"tcp", false, 10, -1, signalUnknown},
		{"tcp", true, 2000001, 100, signalUnknown},
	}
	for _, test := range tests {
		if got := monitorLevel(test.protocol, test.muted, test.micros, test.loss); got != test.want {
			t.Errorf("monitorLevel(%+v) = %d", test, got)
		}
	}
}

func TestUnauthorizedReloginAndRetry(t *testing.T) {
	fixture, upstream := newUpstreamFixture(t,
		testReply{status: http.StatusUnauthorized, body: "{\"message\":\"expired\"}"},
		testReply{status: http.StatusOK, body: "{\"items\":[{\"id\":\"one\",\"name\":\"One\",\"status\":\"up\",\"info\":{\"cpu\":1},\"updated\":1764331260}]}"},
	)
	clock := &testClock{now: time.Date(2026, 11, 28, 12, 0, 0, 0, time.UTC)}
	bridge := newTestBridge(t, upstream.URL, clock)

	snapshot := bridge.getSnapshot(context.Background())
	if !snapshot.Fresh || len(snapshot.Hosts) != 1 {
		t.Fatalf("snapshot after re-login = %+v, want fresh with one host", snapshot)
	}
	fixture.mu.Lock()
	defer fixture.mu.Unlock()
	if fixture.loginCount != 2 {
		t.Errorf("login count = %d, want 2 (startup + one re-login)", fixture.loginCount)
	}
	if fixture.systemsCount != 2 {
		t.Errorf("systems count = %d, want 2", fixture.systemsCount)
	}
	if fixture.networkCount != 1 {
		t.Errorf("network count = %d, want 1", fixture.networkCount)
	}
}

func TestUnauthorizedRetryIsLimitedToOneRelogin(t *testing.T) {
	fixture, upstream := newUpstreamFixture(t,
		testReply{status: http.StatusUnauthorized, body: "{\"message\":\"expired\"}"},
		testReply{status: http.StatusUnauthorized, body: "{\"message\":\"still expired\"}"},
	)
	clock := &testClock{now: time.Date(2026, 11, 28, 12, 0, 0, 0, time.UTC)}
	bridge := newTestBridge(t, upstream.URL, clock)

	snapshot := bridge.getSnapshot(context.Background())
	if snapshot.Fresh {
		t.Fatal("fresh = true, want false after repeated 401")
	}
	if len(snapshot.Hosts) != 0 || snapshot.Devices.Total != 0 {
		t.Fatalf("empty snapshot = %+v, want no hosts/devices", snapshot)
	}
	if snapshot.Schema != 2 {
		t.Fatalf("schema = %d, want 2", snapshot.Schema)
	}
	fixture.mu.Lock()
	defer fixture.mu.Unlock()
	if fixture.loginCount != 2 {
		t.Errorf("login count = %d, want 2", fixture.loginCount)
	}
	if fixture.systemsCount != 2 {
		t.Errorf("systems count = %d, want 2", fixture.systemsCount)
	}
}

func TestUpstreamFailureKeepsLastSnapshot(t *testing.T) {
	systems := `{"items":[{"id":"router","name":"Router","status":"up","info":{"cpu":42,"mp":51,"dp":33,"dt":44},"updated":1764331260}]}`
	network := `{"items":[{"protocol":"icmp","target":"router.local","enabled":true,"res":22000,"loss1h":0}]}`
	fixture, upstream := newUpstreamFixture(t,
		testReply{status: http.StatusOK, body: systems},
		testReply{status: http.StatusInternalServerError, body: "{\"message\":\"upstream down\"}"},
	)
	fixture.setNetworkReplies(testReply{status: http.StatusOK, body: network})
	clock := &testClock{now: time.Date(2026, 11, 28, 12, 0, 0, 0, time.UTC)}
	bridge := newTestBridge(t, upstream.URL, clock)

	first := bridge.getSnapshot(context.Background())
	if !first.Fresh || len(first.Hosts) != 1 || len(first.Network.ICMP) != 1 {
		t.Fatalf("first snapshot = %+v, want fresh hosts and network data", first)
	}

	clock.Advance(21 * time.Second)
	second := bridge.getSnapshot(context.Background())
	if second.Fresh {
		t.Fatal("second snapshot fresh = true, want false")
	}
	if len(second.Hosts) != 1 || second.Hosts[0].ID != "router" || second.Hosts[0].CPU != 42 {
		t.Fatalf("stale hosts = %+v, want previous host", second.Hosts)
	}
	if second.Devices.Total != 1 || len(second.Devices.Items) != 1 {
		t.Fatalf("stale devices = %+v, want previous summary", second.Devices)
	}
	if len(second.Network.ICMP) != 1 || second.Network.ICMP[0].Latency != 22 {
		t.Fatalf("stale network = %+v, want previous network summary", second.Network)
	}
	if second.TS != clock.now.Unix() {
		t.Errorf("stale snapshot ts = %d, want %d", second.TS, clock.now.Unix())
	}

	third := bridge.getSnapshot(context.Background())
	if third.Fresh || third.Hosts[0].ID != "router" {
		t.Fatalf("cached stale snapshot = %+v, want fresh=false and previous host", third)
	}
	fixture.mu.Lock()
	defer fixture.mu.Unlock()
	if fixture.systemsCount != 2 {
		t.Errorf("systems count = %d, want 2 (third request served from cache)", fixture.systemsCount)
	}
	if fixture.networkCount != 1 {
		t.Errorf("network count = %d, want 1 (refresh stopped after systems failure)", fixture.networkCount)
	}
}

func TestNetworkFailureKeepsLastSnapshot(t *testing.T) {
	systems := `{"items":[{"id":"router","name":"Router","status":"up","info":{"cpu":12,"mp":40,"dp":30},"updated":1764331260}]}`
	network := `{"items":[{"protocol":"tcp","target":"router.local:443","enabled":true,"res":41000,"loss1h":1.5}]}`
	fixture, upstream := newUpstreamFixture(t,
		testReply{status: http.StatusOK, body: systems},
		testReply{status: http.StatusOK, body: systems},
	)
	fixture.setNetworkReplies(
		testReply{status: http.StatusOK, body: network},
		testReply{status: http.StatusInternalServerError, body: "{\"message\":\"network collection failed\"}"},
	)
	clock := &testClock{now: time.Date(2026, 11, 28, 12, 0, 0, 0, time.UTC)}
	bridge := newTestBridge(t, upstream.URL, clock)

	first := bridge.getSnapshot(context.Background())
	if !first.Fresh || len(first.Network.TCP) != 1 {
		t.Fatalf("first snapshot = %+v, want fresh network data", first)
	}

	clock.Advance(21 * time.Second)
	second := bridge.getSnapshot(context.Background())
	if second.Fresh {
		t.Fatal("second snapshot fresh = true, want false")
	}
	if second.Devices.Total != 1 || len(second.Network.TCP) != 1 || second.Network.TCP[0].Latency != 41 {
		t.Fatalf("stale snapshot = %+v, want previous devices and network data", second)
	}

	fixture.mu.Lock()
	defer fixture.mu.Unlock()
	if fixture.systemsCount != 2 || fixture.networkCount != 2 {
		t.Errorf("upstream counts = systems:%d network:%d, want 2/2", fixture.systemsCount, fixture.networkCount)
	}
}

func TestHealthAndUnsupportedRoutes(t *testing.T) {
	systems := `{"items":[{"id":"node-1","name":"Node One","status":"up","info":{"cpu":1,"mp":2,"dp":3},"updated":1}]}`
	_, upstream := newUpstreamFixture(t, testReply{status: http.StatusOK, body: systems})
	clock := &testClock{now: time.Date(2026, 11, 28, 12, 0, 0, 0, time.UTC)}
	bridge := newTestBridge(t, upstream.URL, clock)
	front := httptest.NewServer(bridge.Handler())
	defer front.Close()

	resp, err := http.Get(front.URL + "/healthz")
	if err != nil {
		t.Fatal(err)
	}
	if resp.StatusCode != http.StatusOK {
		t.Fatalf("healthz status = %d", resp.StatusCode)
	}
	var health struct {
		Status string `json:"status"`
		Schema int `json:"schema"`
		Fresh bool `json:"fresh"`
		Devices int `json:"devices"`
		Named int `json:"named_devices"`
		Identified int `json:"identified_devices"`
		Legacy int `json:"legacy_hosts"`
	}
	if err := json.NewDecoder(resp.Body).Decode(&health); err != nil {
		t.Fatalf("decode healthz: %v", err)
	}
	if health.Status != "ok" || health.Schema != snapshotSchema || !health.Fresh || health.Devices != 1 || health.Named != 1 || health.Identified != 1 || health.Legacy != 1 {
		t.Fatalf("healthz = %+v, want one fresh named and identified device", health)
	}
	resp.Body.Close()

	resp, err = http.Get(front.URL + "/not-allowed")
	if err != nil {
		t.Fatal(err)
	}
	resp.Body.Close()
	if resp.StatusCode != http.StatusNotFound {
		t.Fatalf("unsupported route status = %d, want 404", resp.StatusCode)
	}
}

func TestLoadConfigDefaultsAndValidation(t *testing.T) {
	t.Setenv("BESZEL_URL", "http://192.168.1.1:8090/")
	t.Setenv("BESZEL_IDENTITY", "readonly@example.invalid")
	t.Setenv("BESZEL_PASSWORD", "test-password")
	t.Setenv("LISTEN_ADDR", "")
	t.Setenv("CACHE_TTL", "")

	cfg, err := LoadConfig()
	if err != nil {
		t.Fatalf("LoadConfig() error = %v", err)
	}
	if cfg.BeszelURL != "http://192.168.1.1:8090" {
		t.Errorf("BeszelURL = %q", cfg.BeszelURL)
	}
	if cfg.ListenAddr != defaultListenAddr || cfg.CacheTTL != defaultCacheTTL {
		t.Errorf("defaults = listen:%q cache:%s", cfg.ListenAddr, cfg.CacheTTL)
	}

	t.Setenv("CACHE_TTL", "not-a-duration")
	if _, err := LoadConfig(); err == nil || !strings.Contains(err.Error(), "CACHE_TTL") {
		t.Errorf("invalid CACHE_TTL error = %v", err)
	}
}

func TestSnapshotIsCappedToFirmwareContract(t *testing.T) {
	body := `{"items":[`
	for i := 0; i < 6; i++ {
		if i > 0 {
			body += ","
		}
		id := strings.Repeat("i", 80)
		name := strings.Repeat("名", 80)
		status := strings.Repeat("s", 40)
		body += `{"id":"` + id + `","name":"` + name + `","status":"` + status + `","info":{"cpu":1,"mp":2,"dp":3,"dt":4},"updated":1764331260}`
	}
	body += `]}`

	_, upstream := newUpstreamFixture(t, testReply{status: http.StatusOK, body: body})
	clock := &testClock{now: time.Date(2026, 11, 28, 12, 0, 0, 0, time.UTC)}
	bridge := newTestBridge(t, upstream.URL, clock)
	front := httptest.NewServer(bridge.Handler())
	defer front.Close()

	resp, err := http.Get(front.URL + "/v1/snapshot")
	if err != nil {
		t.Fatal(err)
	}
	defer resp.Body.Close()
	raw, err := io.ReadAll(resp.Body)
	if err != nil {
		t.Fatal(err)
	}
	if len(raw) > maxSnapshotBytes {
		t.Fatalf("snapshot bytes = %d, max = %d", len(raw), maxSnapshotBytes)
	}
	if resp.ContentLength != int64(len(raw)) {
		t.Fatalf("content length = %d, body = %d", resp.ContentLength, len(raw))
	}
	var snapshot Snapshot
	if err := json.Unmarshal(raw, &snapshot); err != nil {
		t.Fatal(err)
	}
	if len(snapshot.Hosts) != maxLegacyHosts {
		t.Fatalf("hosts = %d, want %d", len(snapshot.Hosts), maxLegacyHosts)
	}
	if snapshot.Devices.Total != 6 {
		t.Fatalf("devices total = %d, want 6", snapshot.Devices.Total)
	}
	if len([]rune(snapshot.Hosts[0].Name)) != maxHostNameRunes {
		t.Fatalf("name runes = %d, want %d", len([]rune(snapshot.Hosts[0].Name)), maxHostNameRunes)
	}
}
