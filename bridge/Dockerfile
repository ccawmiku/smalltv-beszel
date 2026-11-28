FROM golang:1.23.4-alpine3.20 AS build

WORKDIR /src
COPY go.mod ./
RUN go mod download
COPY main.go config.go bridge.go ./
RUN CGO_ENABLED=0 GOOS=linux GOARCH=amd64 go build -trimpath -ldflags="-s -w" -o /out/smalltv-beszel-bridge .

FROM alpine:3.20.3

RUN apk add --no-cache ca-certificates && addgroup -S bridge && adduser -S -G bridge -h /app bridge

WORKDIR /app
COPY --from=build /out/smalltv-beszel-bridge /app/smalltv-beszel-bridge

USER bridge
EXPOSE 8092

HEALTHCHECK --interval=30s --timeout=5s --start-period=10s --retries=3 CMD wget -q -O /dev/null http://127.0.0.1:8092/healthz || exit 1

ENTRYPOINT ["/app/smalltv-beszel-bridge"]
