package main

import (
	"context"
	"encoding/json"
	"io"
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
	replies      []testReply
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
		if r.URL.RawQuery != "perPage=50&sort=name&fields=id,name,status,info,updated" {
			http.Error(w, "unexpected query", http.StatusBadRequest)
			return
		}
		if r.Header.Get("Authorization") != "Bearer test-token" {
			http.Error(w, "unauthorized", http.StatusUnauthorized)
			return
		}

		u.mu.Lock()
		index := u.systemsCount
		u.systemsCount++
		if index >= len(u.replies) {
			index = len(u.replies) - 1
		}
		reply := testReply{status: http.StatusInternalServerError, body: "{}"}
		if index >= 0 {
			reply = u.replies[index]
		}
		u.mu.Unlock()

		w.Header().Set("Content-Type", "application/json")
		w.WriteHeader(reply.status)
		_, _ = io.WriteString(w, reply.body)

	default:
		http.NotFound(w, r)
	}
}

func newUpstreamFixture(t *testing.T, replies ...testReply) (*upstreamFixture, *httptest.Server) {
	t.Helper()
	fixture := &upstreamFixture{replies: replies}
	server := httptest.NewServer(http.HandlerFunc(fixture.handler))
	t.Cleanup(server.Close)
	return fixture, server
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
		"{\"id\":\"router\",\"name\":\"Router\",\"status\":\"up\",\"updated\":\"" + updated + "\",\"info\":{\"cpu\":12.6,\"mp\":34.4,\"dp\":50.5,\"dt\":70.5}}," +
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
	if len(snapshot.Hosts) != 0 {
		t.Fatalf("len(hosts) = %d, want 0", len(snapshot.Hosts))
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
	fixture, upstream := newUpstreamFixture(t,
		testReply{status: http.StatusOK, body: "{\"items\":[{\"id\":\"router\",\"name\":\"Router\",\"status\":\"up\",\"info\":{\"cpu\":42,\"mp\":51,\"dp\":33,\"dt\":44},\"updated\":1764331260}]}"},
		testReply{status: http.StatusInternalServerError, body: "{\"message\":\"upstream down\"}"},
	)
	clock := &testClock{now: time.Date(2026, 11, 28, 12, 0, 0, 0, time.UTC)}
	bridge := newTestBridge(t, upstream.URL, clock)

	first := bridge.getSnapshot(context.Background())
	if !first.Fresh || len(first.Hosts) != 1 {
		t.Fatalf("first snapshot = %+v, want fresh one-host snapshot", first)
	}

	clock.Advance(21 * time.Second)
	second := bridge.getSnapshot(context.Background())
	if second.Fresh {
		t.Fatal("second snapshot fresh = true, want false")
	}
	if len(second.Hosts) != 1 || second.Hosts[0].ID != "router" || second.Hosts[0].CPU != 42 {
		t.Fatalf("stale snapshot = %+v, want previous host", second)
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
}

func TestHealthAndUnsupportedRoutes(t *testing.T) {
	_, upstream := newUpstreamFixture(t, testReply{status: http.StatusOK, body: "{\"items\":[]}"})
	clock := &testClock{now: time.Date(2026, 11, 28, 12, 0, 0, 0, time.UTC)}
	bridge := newTestBridge(t, upstream.URL, clock)
	front := httptest.NewServer(bridge.Handler())
	defer front.Close()

	resp, err := http.Get(front.URL + "/healthz")
	if err != nil {
		t.Fatal(err)
	}
	resp.Body.Close()
	if resp.StatusCode != http.StatusOK {
		t.Fatalf("healthz status = %d", resp.StatusCode)
	}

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
	if len(snapshot.Hosts) != maxHosts {
		t.Fatalf("hosts = %d, want %d", len(snapshot.Hosts), maxHosts)
	}
	if len([]rune(snapshot.Hosts[0].Name)) != maxHostNameRunes {
		t.Fatalf("name runes = %d, want %d", len([]rune(snapshot.Hosts[0].Name)), maxHostNameRunes)
	}
}
