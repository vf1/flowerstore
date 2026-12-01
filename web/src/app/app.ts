import { Component, OnDestroy, OnInit, signal } from '@angular/core';

type Item = { sku: string; name: string; qty: number };
type Order = { id: string; status: string; items?: Item[] | null };

@Component({
  selector: 'app-root',
  templateUrl: './app.html',
  styleUrl: './app.css',
})
export class App implements OnInit, OnDestroy {
  orders = signal<Order[]>([]);
  importMsg = signal('');
  listMsg = signal('Автообновление каждые 5 с');
  busy = signal(false);
  refreshing = signal(false);
  loaded = signal(false);
  listError = signal(false);
  private timer?: ReturnType<typeof setInterval>;
  private quietFails = 0;
  private onVisible = () => {
    if (!document.hidden) this.load(true);
  };

  async ngOnInit() {
    await this.load();
    this.timer = setInterval(() => this.load(true), 5000);
    document.addEventListener('visibilitychange', this.onVisible);
    window.addEventListener('focus', this.onVisible);
  }

  ngOnDestroy() {
    clearInterval(this.timer);
    document.removeEventListener('visibilitychange', this.onVisible);
    window.removeEventListener('focus', this.onVisible);
  }

  label(s: string): string {
    if (s === 'ISSUED') return 'Выдан';
    if (s === 'NEW') return 'Новый';
    return s;
  }

  async load(quiet = false) {
    if (quiet && (this.busy() || this.refreshing())) return;
    if (!quiet) {
      this.refreshing.set(true);
      this.listMsg.set('Обновление…');
    }
    try {
      const r = await fetch(`/api/orders`);
      if (!r.ok) {
        let d = `HTTP ${r.status}`;
        try {
          const ej = await r.json();
          if (ej.error) d += ` — ${ej.error}`;
        } catch { /* тело ошибки не разобрать */ }
        throw new Error(d);
      }
      const j = await r.json();
      this.orders.set(j.orders ?? []);
      this.quietFails = 0;
      this.listError.set(false);
      this.listMsg.set(`Автообновление каждые 5 с · обновлено ${new Date().toLocaleTimeString()}`);
    } catch (e) {
      if (quiet) {
        this.quietFails++;
        if (this.quietFails >= 2) {
          this.listError.set(true);
          this.listMsg.set('нет связи с сервером (автообновление) — показано последнее состояние');
        }
        return;
      }
      const d = e instanceof Error ? e.message : '';
      this.listError.set(true);
      this.listMsg.set(`ошибка загрузки: ${d.startsWith('HTTP') ? d : 'нет связи с сервером'}`);
    } finally {
      if (!quiet) {
        this.refreshing.set(false);
        this.loaded.set(true);
      }
    }
  }

  async onFile(ev: Event) {
    const input = ev.target as HTMLInputElement;
    const f = input.files?.[0];
    if (!f) return;
    this.importMsg.set('');
    this.busy.set(true);
    try {
      const r = await fetch(`/api/orders/import`, {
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
        this.importMsg.set(`ошибка импорта: ${d}`);
        return;
      }
      const j = await r.json();
      this.importMsg.set(j.existed?.length ? 'заказ уже был импортирован' : 'заказ импортирован');
      try {
        const l = await fetch(`/api/orders`);
        if (!l.ok) {
          let d = `HTTP ${l.status}`;
          try {
            const ej = await l.json();
            if (ej.error) d += ` — ${ej.error}`;
          } catch { /* тело ошибки не разобрать */ }
          throw new Error(d);
        }
        const lj = await l.json();
        this.orders.set(lj.orders ?? []);
        this.quietFails = 0;
        this.listError.set(false);
        this.listMsg.set(`Автообновление каждые 5 с · обновлено ${new Date().toLocaleTimeString()}`);
      } catch (e2) {
        const d2 = e2 instanceof Error ? e2.message : '';
        this.listError.set(true);
        this.listMsg.set(
          `импорт выполнен, но список не обновился: ${d2.startsWith('HTTP') ? d2 : 'нет связи с сервером'}`,
        );
      }
    } catch (e) {
      const d = e instanceof Error ? e.message : '';
      this.importMsg.set(`ошибка импорта: ${d.startsWith('HTTP') ? d : 'нет связи с сервером'}`);
    } finally {
      this.busy.set(false);
      input.value = '';
    }
  }
}
