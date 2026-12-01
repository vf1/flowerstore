ADDR ?= :8080
DB ?= $(CURDIR)/bin/flowerstore.db

.PHONY: back-build back-run back-test

back-build:
	mkdir -p bin && cd backend && go build -o ../bin/flowerstore .

back-run: back-build
	ADDR=$(ADDR) DB=$(DB) ./bin/flowerstore

back-test:
	cd backend && go test -race ./...
