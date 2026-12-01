package main

import (
	"encoding/json"
	"fmt"
	"net/http"
)

type importItem struct {
	SKU  string `json:"sku"`
	Name string `json:"name"`
	Qty  int    `json:"qty"`
}

type importOrder struct {
	ID     string       `json:"id"`
	Items  []importItem `json:"items"`
	Status string       `json:"status"`
}

type importRequest struct {
	Orders []importOrder `json:"orders"`
}

type handler struct {
	store *Store
}

func writeJSON(w http.ResponseWriter, code int, v any) {
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(code)
	_ = json.NewEncoder(w).Encode(v)
}

func writeError(w http.ResponseWriter, code int, msg string) {
	writeJSON(w, code, map[string]string{"error": msg})
}

func cors(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Access-Control-Allow-Origin", "*")
		w.Header().Set("Access-Control-Allow-Methods", "GET, POST, OPTIONS")
		w.Header().Set("Access-Control-Allow-Headers", "Content-Type")
		if r.Method == http.MethodOptions {
			w.WriteHeader(http.StatusNoContent)
			return
		}
		next.ServeHTTP(w, r)
	})
}

func (h *handler) importOrders(w http.ResponseWriter, r *http.Request) {
	r.Body = http.MaxBytesReader(w, r.Body, 1<<20)
	var req importRequest
	if err := json.NewDecoder(r.Body).Decode(&req); err != nil {
		writeError(w, http.StatusBadRequest, "invalid json")
		return
	}
	if len(req.Orders) == 0 {
		writeError(w, http.StatusBadRequest, "orders is empty")
		return
	}
	for i, o := range req.Orders {
		if o.ID == "" {
			writeError(w, http.StatusBadRequest, fmt.Sprintf("orders[%d].id is empty", i))
			return
		}
	}
	created := []string{}
	existed := []string{}
	states := []Order{}
	raws := make([]string, len(req.Orders))
	for i, o := range req.Orders {
		items := o.Items
		if items == nil {
			items = []importItem{}
		}
		raw, err := json.Marshal(items)
		if err != nil {
			writeError(w, http.StatusBadRequest, "invalid items")
			return
		}
		raws[i] = string(raw)
	}
	// Пакет без транзакции: проверки 400 — до записи, а 500 посреди пакета
	// может оставить частичную вставку. Не усложняли: по условию в файле
	// один заказ, а повтор безопасен (импорт идемпотентен через ON CONFLICT DO NOTHING).
	for i, o := range req.Orders {
		st, isNew, err := h.store.ImportOrder(o.ID, raws[i])
		if err != nil {
			writeError(w, http.StatusInternalServerError, "db error")
			return
		}
		if isNew {
			created = append(created, o.ID)
		} else {
			existed = append(existed, o.ID)
		}
		states = append(states, st)
	}
	code := http.StatusOK
	if len(existed) == 0 {
		code = http.StatusCreated
	}
	writeJSON(w, code, map[string]any{
		"created": created,
		"existed": existed,
		"orders":  states,
	})
}

func (h *handler) listOrders(w http.ResponseWriter, r *http.Request) {
	orders, err := h.store.ListOrders()
	if err != nil {
		writeError(w, http.StatusInternalServerError, "db error")
		return
	}
	if orders == nil {
		orders = []Order{}
	}
	writeJSON(w, http.StatusOK, map[string]any{"orders": orders})
}

func (h *handler) getOrder(w http.ResponseWriter, r *http.Request) {
	id := r.PathValue("id")
	o, found, err := h.store.GetOrder(id)
	if err != nil {
		writeError(w, http.StatusInternalServerError, "db error")
		return
	}
	if !found {
		writeError(w, http.StatusNotFound, "order not found")
		return
	}
	writeJSON(w, http.StatusOK, o)
}

func (h *handler) issueOrder(w http.ResponseWriter, r *http.Request) {
	id := r.PathValue("id")
	o, result, found, err := h.store.IssueOrder(id)
	if err != nil {
		writeError(w, http.StatusInternalServerError, "db error")
		return
	}
	if !found {
		writeError(w, http.StatusNotFound, "order not found")
		return
	}
	if r.URL.Query().Get("chaos_drop") == "1" {
		if hj, ok := w.(http.Hijacker); ok {
			if conn, _, herr := hj.Hijack(); herr == nil {
				_ = conn.Close()
				return
			}
		}
	}
	writeJSON(w, http.StatusOK, map[string]any{
		"id":     o.ID,
		"status": o.Status,
		"result": result,
	})
}
