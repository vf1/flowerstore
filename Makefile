ADDR ?= :8080
DB ?= $(CURDIR)/bin/flowerstore.db
WEB_HOST ?= 0.0.0.0
WEB_PORT ?= 4200
API_URL ?= http://localhost:8080
KASSA_BUILD_DIR ?= $(CURDIR)/bin/kassa-build

.PHONY: back-build back-run back-test back-seed web-run web-build kassa-build kassa-run

back-build:
	mkdir -p bin && cd backend && go build -o ../bin/flowerstore .

back-run: back-build
	ADDR=$(ADDR) DB=$(DB) ./bin/flowerstore

back-test:
	cd backend && go test -race ./...

back-seed:
	for f in seed/*.json; do curl -s -X POST $(API_URL)/api/orders/import -d @$$f > /dev/null; done && curl -s $(API_URL)/api/orders

web-run:
	cd web && [ -d node_modules ] || npm install && NG_CLI_ANALYTICS=false npx ng serve --host $(WEB_HOST) --port $(WEB_PORT) --proxy-config proxy.conf.json

web-build:
	cd web && [ -d node_modules ] || npm install && NG_CLI_ANALYTICS=false npx ng build

kassa-build:
	mkdir -p $(KASSA_BUILD_DIR) && cmake -S kassa -B $(KASSA_BUILD_DIR) -DCMAKE_BUILD_TYPE=Release && cmake --build $(KASSA_BUILD_DIR)

kassa-run: kassa-build
	API_URL=$(API_URL) $(KASSA_BUILD_DIR)/kassa $${KASSA_ARGS:-}
