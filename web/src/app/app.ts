import { Component, OnInit, signal } from '@angular/core';

type Item = { sku: string; name: string; qty: number };
type Order = { id: string; status: string; items: Item[] };

function apiBase(): string {
  const q = new URLSearchParams(location.search).get('api');
  if (q) return q.replace(/\/$/, '');
  return `http://${location.hostname}:8080`;
}

@Component({
  selector: 'app-root',
  templateUrl: './app.html',
  styleUrl: './app.css',
})
export class App implements OnInit {
  orders = signal<Order[]>([]);
  msg = signal('');
  busy = signal(false);

  async ngOnInit() {
    await this.load();
  }

  label(s: string): string {
    return s === 'ISSUED' ? 'Выдан' : 'Новый';
  }

  async load() {
    this.busy.set(true);
    try {
      const r = await fetch(`${apiBase()}/api/orders`);
      if (!r.ok) throw new Error(`HTTP ${r.status}`);
      const j = await r.json();
      this.orders.set(j.orders ?? []);
    } catch (e) {
      const d = e instanceof Error ? e.message : '';
      this.msg.set(`ошибка загрузки: ${d.startsWith('HTTP') ? d : 'нет связи с сервером'}`);
    } finally {
      this.busy.set(false);
    }
  }

  async onFile(ev: Event) {
    const input = ev.target as HTMLInputElement;
    const f = input.files?.[0];
    if (!f) return;
    this.msg.set('');
    this.busy.set(true);
    try {
      const r = await fetch(`${apiBase()}/api/orders/import`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: await f.text(),
      });
      if (!r.ok) {
        let d = `HTTP ${r.status}`;
        try {
          const ej = await r.json();
          if (ej.error) d += ` — ${ej.error}`;
        } catch { /* тело ошибки не разобрать */ }
        this.msg.set(`ошибка импорта: ${d}`);
        return;
      }
      const j = await r.json();
      this.msg.set(j.existed?.length ? 'заказ уже был импортирован' : 'заказ импортирован');
      const l = await fetch(`${apiBase()}/api/orders`);
      if (!l.ok) throw new Error(`HTTP ${l.status}`);
      const lj = await l.json();
      this.orders.set(lj.orders ?? []);
    } catch (e) {
      const d = e instanceof Error ? e.message : '';
      this.msg.set(`ошибка импорта: ${d.startsWith('HTTP') ? d : 'нет связи с сервером'}`);
    } finally {
      this.busy.set(false);
      input.value = '';
    }
  }
}
