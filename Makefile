ADDR ?= :8080
DB ?= $(CURDIR)/bin/flowerstore.db
WEB_HOST ?= 0.0.0.0
WEB_PORT ?= 4200

.PHONY: back-build back-run back-test web-run web-build

back-build:
	mkdir -p bin && cd backend && go build -o ../bin/flowerstore .

back-run: back-build
	ADDR=$(ADDR) DB=$(DB) ./bin/flowerstore

back-test:
	cd backend && go test -race ./...

web-run:
	cd web && [ -d node_modules ] || npm install && NG_CLI_ANALYTICS=false npx ng serve --host $(WEB_HOST) --port $(WEB_PORT)

web-build:
	cd web && [ -d node_modules ] || npm install && NG_CLI_ANALYTICS=false npx ng build
