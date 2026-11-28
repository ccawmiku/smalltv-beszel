package main

import (
	"fmt"
	"net/url"
	"os"
	"strings"
	"time"
)

const (
	defaultListenAddr = ":8092"
	defaultCacheTTL   = 20 * time.Second
)

// Config contains all runtime settings for the bridge.
type Config struct {
	BeszelURL  string
	Identity   string
	Password   string
	ListenAddr string
	CacheTTL   time.Duration
}

// LoadConfig reads and validates configuration from environment variables.
// Password values are never included in returned error messages.
func LoadConfig() (Config, error) {
	cfg := Config{
		ListenAddr: defaultListenAddr,
		CacheTTL:   defaultCacheTTL,
	}

	cfg.BeszelURL = strings.TrimSpace(os.Getenv("BESZEL_URL"))
	cfg.Identity = os.Getenv("BESZEL_IDENTITY")
	cfg.Password = os.Getenv("BESZEL_PASSWORD")

	if cfg.BeszelURL == "" {
		return Config{}, fmt.Errorf("BESZEL_URL is required")
	}
	normalized, err := normalizeBeszelURL(cfg.BeszelURL)
	if err != nil {
		return Config{}, err
	}
	cfg.BeszelURL = normalized

	if cfg.Identity == "" {
		return Config{}, fmt.Errorf("BESZEL_IDENTITY is required")
	}
	if cfg.Password == "" {
		return Config{}, fmt.Errorf("BESZEL_PASSWORD is required")
	}

	if v := strings.TrimSpace(os.Getenv("LISTEN_ADDR")); v != "" {
		cfg.ListenAddr = v
	}
	if v := strings.TrimSpace(os.Getenv("CACHE_TTL")); v != "" {
		d, err := time.ParseDuration(v)
		if err != nil {
			return Config{}, fmt.Errorf("CACHE_TTL must be a valid duration: %w", err)
		}
		if d <= 0 {
			return Config{}, fmt.Errorf("CACHE_TTL must be greater than zero")
		}
		cfg.CacheTTL = d
	}

	return cfg, nil
}

func normalizeBeszelURL(raw string) (string, error) {
	raw = strings.TrimSpace(raw)
	if raw == "" {
		return "", fmt.Errorf("BESZEL_URL is required")
	}

	u, err := url.Parse(raw)
	if err != nil {
		return "", fmt.Errorf("BESZEL_URL is invalid: %w", err)
	}
	if (u.Scheme != "http" && u.Scheme != "https") || u.Host == "" {
		return "", fmt.Errorf("BESZEL_URL must be an absolute http(s) URL")
	}
	if u.User != nil {
		return "", fmt.Errorf("BESZEL_URL must not contain embedded credentials")
	}
	if u.RawQuery != "" || u.Fragment != "" {
		return "", fmt.Errorf("BESZEL_URL must not contain a query or fragment")
	}

	return strings.TrimRight(u.String(), "/"), nil
}
