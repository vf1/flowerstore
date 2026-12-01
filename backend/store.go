package main

import (
	"database/sql"
	"encoding/json"
	"fmt"
	"time"

	_ "modernc.org/sqlite"
)

type Item struct {
	SKU  string `json:"sku"`
	Name string `json:"name"`
	Qty  int    `json:"qty"`
}

type Order struct {
	ID        string          `json:"id"`
	Status    string          `json:"status"`
	Items     json.RawMessage `json:"items"`
	CreatedAt string          `json:"created_at"`
	UpdatedAt string          `json:"updated_at"`
	IssuedAt  *string         `json:"issued_at"`
}

const (
	StatusNew    = "NEW"
	StatusIssued = "ISSUED"
)

type Store struct {
	db *sql.DB
}

func openStore(path string) (*Store, error) {
	dsn := path
	if path == ":memory:" {
		dsn = "file::memory:?cache=shared"
	} else {
		dsn = fmt.Sprintf("file:%s?_pragma=journal_mode(WAL)&_pragma=busy_timeout(5000)&_pragma=synchronous(NORMAL)&_pragma=foreign_keys(ON)", path)
	}
	db, err := sql.Open("sqlite", dsn)
	if err != nil {
		return nil, err
	}
	db.SetMaxOpenConns(10)
	if _, err := db.Exec(`CREATE TABLE IF NOT EXISTS orders (
		external_id TEXT PRIMARY KEY,
		status TEXT NOT NULL DEFAULT 'NEW' CHECK(status IN ('NEW','ISSUED')),
		items_json TEXT NOT NULL DEFAULT '[]',
		created_at TEXT NOT NULL,
		updated_at TEXT NOT NULL,
		issued_at TEXT NULL
	)`); err != nil {
		db.Close()
		return nil, err
	}
	return &Store{db: db}, nil
}

func (s *Store) Close() error {
	return s.db.Close()
}

func utcnow() string {
	return time.Now().UTC().Format(time.RFC3339Nano)
}

func scanOrder(row *sql.Row) (Order, bool, error) {
	var o Order
	var items string
	var issued sql.NullString
	err := row.Scan(&o.ID, &o.Status, &items, &o.CreatedAt, &o.UpdatedAt, &issued)
	if err == sql.ErrNoRows {
		return Order{}, false, nil
	}
	if err != nil {
		return Order{}, false, err
	}
	o.Items = json.RawMessage(items)
	if issued.Valid {
		v := issued.String
		o.IssuedAt = &v
	}
	return o, true, nil
}

func (s *Store) GetOrder(id string) (Order, bool, error) {
	return scanOrder(s.db.QueryRow(
		`SELECT external_id, status, items_json, created_at, updated_at, issued_at FROM orders WHERE external_id = ?`, id))
}

func (s *Store) ListOrders() ([]Order, error) {
	rows, err := s.db.Query(
		`SELECT external_id, status, items_json, created_at, updated_at, issued_at FROM orders ORDER BY external_id`)
	if err != nil {
		return nil, err
	}
	defer rows.Close()
	out := []Order{}
	for rows.Next() {
		var o Order
		var items string
		var issued sql.NullString
		if err := rows.Scan(&o.ID, &o.Status, &items, &o.CreatedAt, &o.UpdatedAt, &issued); err != nil {
			return nil, err
		}
		o.Items = json.RawMessage(items)
		if issued.Valid {
			v := issued.String
			o.IssuedAt = &v
		}
		out = append(out, o)
	}
	return out, rows.Err()
}

func (s *Store) ImportOrder(id, items string) (Order, bool, error) {
	now := utcnow()
	res, err := s.db.Exec(
		`INSERT INTO orders(external_id, status, items_json, created_at, updated_at)
		 VALUES(?, 'NEW', ?, ?, ?)
		 ON CONFLICT(external_id) DO NOTHING`,
		id, items, now, now)
	if err != nil {
		return Order{}, false, err
	}
	if n, _ := res.RowsAffected(); n == 1 {
		o, found, err := s.GetOrder(id)
		if err != nil {
			return Order{}, false, err
		}
		if !found {
			return Order{}, false, fmt.Errorf("order %s not found after insert", id)
		}
		return o, true, nil
	}
	o, found, err := s.GetOrder(id)
	if err != nil {
		return Order{}, false, err
	}
	if !found {
		return Order{}, false, fmt.Errorf("order %s not found after conflict", id)
	}
	return o, false, nil
}

func (s *Store) IssueOrder(id string) (Order, string, bool, error) {
	now := utcnow()
	res, err := s.db.Exec(
		`UPDATE orders SET status = 'ISSUED',
			issued_at = COALESCE(issued_at, ?), updated_at = ?
		 WHERE external_id = ? AND status = 'NEW'`,
		now, now, id)
	if err != nil {
		return Order{}, "", false, err
	}
	if n, _ := res.RowsAffected(); n == 1 {
		o, found, err := s.GetOrder(id)
		if err != nil {
			return Order{}, "", false, err
		}
		if !found {
			return Order{}, "", false, fmt.Errorf("order %s not found after issue", id)
		}
		return o, "issued", true, nil
	}
	o, found, err := s.GetOrder(id)
	if err != nil {
		return Order{}, "", false, err
	}
	if !found {
		return Order{}, "", false, nil
	}
	return o, "already_issued", true, nil
}
