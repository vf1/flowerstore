package main

import (
	"bytes"
	"encoding/json"
	"io"
	"net/http"
	"net/http/httptest"
	"path/filepath"
	"sync"
	"testing"
)

const orderFixture = `{"orders":[{"id":"MP-1001","status":"NEW","items":[{"sku":"B-101","name":"Букет «Нежность»","qty":1}]}]}`

type orderState struct {
	ID     string `json:"id"`
	Status string `json:"status"`
}

type importResp struct {
	Created []string     `json:"created"`
	Existed []string     `json:"existed"`
	Orders  []orderState `json:"orders"`
}

type issueResp struct {
	ID     string `json:"id"`
	Status string `json:"status"`
	Result string `json:"result"`
}

type listResp struct {
	Orders []orderState `json:"orders"`
}

type testServer struct {
	t      *testing.T
	url    string
	client *http.Client
}

func newTestServer(t *testing.T) *testServer {
	t.Helper()
	store, err := openStore(filepath.Join(t.TempDir(), "test.db"))
	if err != nil {
		t.Fatalf("open store: %v", err)
	}
	srv := httptest.NewServer(cors(newRouter(store)))
	t.Cleanup(func() {
		srv.Close()
		store.Close()
	})
	return &testServer{
		t:      t,
		url:    srv.URL,
		client: &http.Client{Transport: &http.Transport{DisableKeepAlives: true}},
	}
}

func (s *testServer) raw(method, path, body string) (int, []byte, error) {
	s.t.Helper()
	var r io.Reader
	if body != "" {
		r = bytes.NewBufferString(body)
	}
	req, err := http.NewRequest(method, s.url+path, r)
	if err != nil {
		s.t.Fatalf("new request: %v", err)
	}
	if body != "" {
		req.Header.Set("Content-Type", "application/json")
	}
	resp, err := s.client.Do(req)
	if err != nil {
		return 0, nil, err
	}
	defer resp.Body.Close()
	b, err := io.ReadAll(resp.Body)
	if err != nil {
		s.t.Fatalf("read body: %v", err)
	}
	return resp.StatusCode, b, nil
}

func (s *testServer) postImport(body string) (int, importResp, error) {
	s.t.Helper()
	code, b, err := s.raw(http.MethodPost, "/api/orders/import", body)
	if err != nil {
		return 0, importResp{}, err
	}
	var out importResp
	if err := json.Unmarshal(b, &out); err != nil {
		s.t.Fatalf("decode import response: %v", err)
	}
	return code, out, nil
}

func (s *testServer) postIssue(id, query string) (int, issueResp, error) {
	s.t.Helper()
	code, b, err := s.raw(http.MethodPost, "/api/orders/"+id+"/issue"+query, "")
	if err != nil {
		return 0, issueResp{}, err
	}
	var out issueResp
	if err := json.Unmarshal(b, &out); err != nil {
		s.t.Fatalf("decode issue response: %v", err)
	}
	return code, out, nil
}

func (s *testServer) list() listResp {
	s.t.Helper()
	code, b, err := s.raw(http.MethodGet, "/api/orders", "")
	if err != nil || code != http.StatusOK {
		s.t.Fatalf("list: code=%d err=%v", code, err)
	}
	var out listResp
	if err := json.Unmarshal(b, &out); err != nil {
		s.t.Fatalf("decode list: %v", err)
	}
	return out
}

func (s *testServer) get(id string) (int, orderState) {
	s.t.Helper()
	code, b, err := s.raw(http.MethodGet, "/api/orders/"+id, "")
	if err != nil {
		s.t.Fatalf("get: %v", err)
	}
	if code != http.StatusOK {
		return code, orderState{}
	}
	var out orderState
	if err := json.Unmarshal(b, &out); err != nil {
		s.t.Fatalf("decode get: %v", err)
	}
	return code, out
}

func TestImportIssueReimport(t *testing.T) {
	s := newTestServer(t)

	code, ir, err := s.postImport(orderFixture)
	if err != nil || code != http.StatusCreated || len(ir.Created) != 1 {
		t.Fatalf("import: code=%d created=%v err=%v", code, ir.Created, err)
	}

	orders := s.list()
	if len(orders.Orders) != 1 || orders.Orders[0].Status != StatusNew {
		t.Fatalf("list after import: %+v", orders.Orders)
	}

	code, iss, err := s.postIssue("MP-1001", "")
	if err != nil || code != http.StatusOK || iss.Result != "issued" || iss.Status != StatusIssued {
		t.Fatalf("issue: code=%d resp=%+v err=%v", code, iss, err)
	}

	code, ir, err = s.postImport(orderFixture)
	if err != nil || code != http.StatusOK || len(ir.Existed) != 1 {
		t.Fatalf("reimport: code=%d existed=%v err=%v", code, ir.Existed, err)
	}
	if ir.Orders[0].Status != StatusIssued {
		t.Fatalf("reimport overwrote status: %+v", ir.Orders[0])
	}

	orders = s.list()
	if len(orders.Orders) != 1 || orders.Orders[0].Status != StatusIssued {
		t.Fatalf("list at end: %+v", orders.Orders)
	}
}

func TestParallelImport(t *testing.T) {
	s := newTestServer(t)
	const n = 8
	start := make(chan struct{})
	codes := make([]int, n)
	errs := make([]error, n)
	var wg sync.WaitGroup
	for i := range n {
		wg.Add(1)
		go func() {
			defer wg.Done()
			<-start
			code, _, err := s.postImport(orderFixture)
			codes[i] = code
			errs[i] = err
		}()
	}
	close(start)
	wg.Wait()

	created := 0
	for i := range n {
		if errs[i] != nil {
			t.Fatalf("worker %d: %v", i, errs[i])
		}
		switch codes[i] {
		case http.StatusCreated:
			created++
		case http.StatusOK:
		default:
			t.Fatalf("worker %d: code=%d", i, codes[i])
		}
	}
	if created != 1 {
		t.Fatalf("created=%d, want 1", created)
	}
	if orders := s.list(); len(orders.Orders) != 1 {
		t.Fatalf("orders=%d, want 1", len(orders.Orders))
	}
}

func TestIssueIdempotent(t *testing.T) {
	s := newTestServer(t)
	if code, _, _ := s.postImport(orderFixture); code != http.StatusCreated {
		t.Fatalf("import: code=%d", code)
	}

	code, first, err := s.postIssue("MP-1001", "")
	if err != nil || code != http.StatusOK || first.Result != "issued" {
		t.Fatalf("first issue: code=%d resp=%+v err=%v", code, first, err)
	}
	code, second, err := s.postIssue("MP-1001", "")
	if err != nil || code != http.StatusOK || second.Result != "already_issued" || second.Status != StatusIssued {
		t.Fatalf("second issue: code=%d resp=%+v err=%v", code, second, err)
	}
}

func TestConcurrentImportAndIssue(t *testing.T) {
	s := newTestServer(t)
	if code, _, _ := s.postImport(orderFixture); code != http.StatusCreated {
		t.Fatalf("import: code=%d", code)
	}

	const nImport = 4
	const nIssue = 4
	start := make(chan struct{})
	var wg sync.WaitGroup
	importCodes := make([]int, nImport)
	importResps := make([]importResp, nImport)
	importErrs := make([]error, nImport)
	issueCodes := make([]int, nIssue)
	issueResps := make([]issueResp, nIssue)
	issueErrs := make([]error, nIssue)
	for i := range nImport {
		wg.Add(1)
		go func() {
			defer wg.Done()
			<-start
			code, resp, err := s.postImport(orderFixture)
			importCodes[i] = code
			importResps[i] = resp
			importErrs[i] = err
		}()
	}
	for i := range nIssue {
		wg.Add(1)
		go func() {
			defer wg.Done()
			<-start
			code, resp, err := s.postIssue("MP-1001", "")
			issueCodes[i] = code
			issueResps[i] = resp
			issueErrs[i] = err
		}()
	}
	close(start)
	wg.Wait()

	for i := range nImport {
		if importErrs[i] != nil || importCodes[i] != http.StatusOK {
			t.Fatalf("import %d: code=%d err=%v", i, importCodes[i], importErrs[i])
		}
		if len(importResps[i].Existed) != 1 || importResps[i].Orders[0].Status != StatusIssued && importResps[i].Orders[0].Status != StatusNew {
			t.Fatalf("import %d: resp=%+v", i, importResps[i])
		}
	}
	issued := 0
	for i := range nIssue {
		if issueErrs[i] != nil || issueCodes[i] != http.StatusOK {
			t.Fatalf("issue %d: code=%d err=%v", i, issueCodes[i], issueErrs[i])
		}
		switch issueResps[i].Result {
		case "issued":
			issued++
		case "already_issued":
		default:
			t.Fatalf("issue %d: result=%q", i, issueResps[i].Result)
		}
		if issueResps[i].Status != StatusIssued {
			t.Fatalf("issue %d: status=%q", i, issueResps[i].Status)
		}
	}
	if issued != 1 {
		t.Fatalf("issued=%d, want 1", issued)
	}

	orders := s.list()
	if len(orders.Orders) != 1 || orders.Orders[0].Status != StatusIssued {
		t.Fatalf("list at end: %+v", orders.Orders)
	}
	code, ir, err := s.postImport(orderFixture)
	if err != nil || code != http.StatusOK || len(ir.Existed) != 1 || ir.Orders[0].Status != StatusIssued {
		t.Fatalf("reimport: code=%d resp=%+v err=%v", code, ir, err)
	}
}

func TestIssueUnknown(t *testing.T) {
	s := newTestServer(t)
	code, _, err := s.postIssue("NOPE", "")
	if err != nil || code != http.StatusNotFound {
		t.Fatalf("issue unknown: code=%d err=%v", code, err)
	}
	if code, _ := s.get("NOPE"); code != http.StatusNotFound {
		t.Fatalf("get unknown: code=%d", code)
	}
}

func TestLostResponseReconcile(t *testing.T) {
	s := newTestServer(t)
	if code, _, _ := s.postImport(orderFixture); code != http.StatusCreated {
		t.Fatalf("import failed")
	}

	_, _, err := s.postIssue("MP-1001", "?chaos_drop=1")
	if err == nil {
		t.Fatalf("expected transport error, got response")
	}

	code, o := s.get("MP-1001")
	if code != http.StatusOK || o.Status != StatusIssued {
		t.Fatalf("reconcile: code=%d order=%+v", code, o)
	}
}

func TestImportValidation(t *testing.T) {
	s := newTestServer(t)
	for _, body := range []string{`{"orders":[]}`, `{"orders":[{}]}`, `not json`} {
		code, _, err := s.postImport(body)
		if err != nil || code != http.StatusBadRequest {
			t.Errorf("body %q: code=%d err=%v, want 400", body, code, err)
		}
	}
}
