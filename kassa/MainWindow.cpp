#include "MainWindow.h"

#include <QCheckBox>
#include <QColor>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QListWidget>
#include <QLabel>
#include <QNetworkReply>
#include <QPushButton>
#include <QSplitter>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>

namespace {

QString statusRu(const QString &s) {
  if (s == "ISSUED") return "Выдан";
  if (s == "NEW") return "Новый";
  return "Неизвестно";
}

inline bool isOrderStatus(const QString &s) { return s == "NEW" || s == "ISSUED"; }

inline QBrush statusBrush(const QString &s) {
  if (s == "ISSUED") return QBrush(QColor(0x1a, 0x7f, 0x37));
  if (s == "NEW") return QBrush();
  return QBrush(QColor(0xb0, 0x1e, 0x1e));  // Неизвестно: parse* не пускает в orders_, ветка оборонительная
}

inline int httpCode(QNetworkReply *rep) {
  return rep->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
}

enum class HttpOutcome { Ok, NotFound, Error };

inline HttpOutcome classifyReply(QNetworkReply *rep) {
  const int http = httpCode(rep);
  if (http == 404) return HttpOutcome::NotFound;
  if (rep->error() != QNetworkReply::NoError || http != 200) return HttpOutcome::Error;
  return HttpOutcome::Ok;
}

inline QString encodedId(const QString &id) {
  return QString::fromLatin1(QUrl::toPercentEncoding(id));
}

QString formatItems(const QJsonValue &items) {
  if (!items.isArray()) return QString();
  QStringList lines;
  for (const auto &v : items.toArray()) {
    const auto o = v.toObject();
    QString sku = o.value("sku").toString();
    if (sku.isEmpty()) sku = "?";
    QString qty = o.value("qty").toVariant().toString();
    if (qty.isEmpty()) qty = "?";
    QString name = o.value("name").toString();
    if (name.isEmpty()) name = "?";
    lines << QString("%1 × %2 — %3").arg(sku, qty, name);
  }
  return lines.join("\n");
}

struct ParsedOrder {
  QString id;
  QString status;
  QString detail;
};

bool parseOrderObject(const QJsonObject &o, ParsedOrder *out) {
  const QString id = o.value("id").toString();
  const QString status = o.value("status").toString();
  const QJsonValue items = o.value("items");
  if (id.isEmpty() || !isOrderStatus(status) || !items.isArray()) return false;
  if (out) *out = {id, status, formatItems(items)};
  return true;
}

bool parseOrderList(const QByteArray &raw, QList<ParsedOrder> *out) {
  QJsonParseError pe;
  const auto doc = QJsonDocument::fromJson(raw, &pe);
  if (pe.error != QJsonParseError::NoError || !doc.isObject()) return false;
  const auto arrVal = doc.object().value("orders");
  if (!arrVal.isArray()) return false;
  const auto arr = arrVal.toArray();
  QList<ParsedOrder> tmp;
  tmp.reserve(arr.size());
  for (const auto &v : arr) {
    if (!v.isObject()) return false;
    ParsedOrder p;
    if (!parseOrderObject(v.toObject(), &p)) return false;
    tmp << p;
  }
  if (out) *out = tmp;
  return true;
}

struct OrderDetail {
  QString status;
  QString detail;
};

bool parseOrderDetail(const QByteArray &raw, OrderDetail *out) {
  QJsonParseError pe;
  const auto doc = QJsonDocument::fromJson(raw, &pe);
  if (pe.error != QJsonParseError::NoError || !doc.isObject()) return false;
  const auto obj = doc.object();
  const QString status = obj.value("status").toString();
  const auto items = obj.value("items");
  if (!isOrderStatus(status) || !items.isArray()) return false;
  if (out) *out = {status, formatItems(items)};
  return true;
}

struct IssueResult {
  QString result;  // issued | already_issued
};

bool parseIssueResult(const QByteArray &raw, IssueResult *out) {
  QJsonParseError pe;
  const auto doc = QJsonDocument::fromJson(raw, &pe);
  if (pe.error != QJsonParseError::NoError || !doc.isObject()) return false;
  const auto obj = doc.object();
  const QString result = obj.value("result").toString();
  const QString status = obj.value("status").toString();
  if ((result != "issued" && result != "already_issued") || status != "ISSUED")
    return false;
  if (out) *out = {result};
  return true;
}

}  // namespace

MainWindow::MainWindow(const QString &apiBase, QWidget *parent)
    : QMainWindow(parent), api_(apiBase) {
  net_ = new QNetworkAccessManager(this);

  auto *central = new QWidget(this);
  auto *top = new QVBoxLayout(central);

  auto *split = new QSplitter(this);

  auto *left = new QWidget(split);
  auto *lv = new QVBoxLayout(left);
  lv->setContentsMargins(0, 0, 0, 0);
  refreshBtn_ = new QPushButton("Обновить", left);
  list_ = new QListWidget(left);
  lv->addWidget(refreshBtn_);
  lv->addWidget(list_, 1);
  split->addWidget(left);

  auto *right = new QWidget(split);
  auto *rv = new QVBoxLayout(right);
  detail_ = new QLabel("Выберите заказ", right);
  detail_->setWordWrap(true);
  detail_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
  issueBtn_ = new QPushButton("Выдать", right);
  reconcileBtn_ = new QPushButton("Сверить", right);
  chaosBox_ = new QCheckBox("Имитировать потерю ответа (?chaos_drop=1)", right);
  state_ = new QLabel("готово", right);
  state_->setWordWrap(true);
  rv->addWidget(detail_);
  rv->addWidget(issueBtn_);
  rv->addWidget(reconcileBtn_);
  rv->addWidget(state_);
  rv->addStretch(1);
  rv->addWidget(chaosBox_);
  auto *apiLabel = new QLabel(api_, right);
  apiLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
  rv->addWidget(apiLabel);
  split->addWidget(right);
  split->setStretchFactor(0, 1);
  split->setStretchFactor(1, 1);
  top->addWidget(split, 1);

  setCentralWidget(central);
  setWindowTitle("касса — выдача заказов");
  resize(720, 420);

  connect(refreshBtn_, &QPushButton::clicked, this, &MainWindow::fetchOrders);
  connect(issueBtn_, &QPushButton::clicked, this, &MainWindow::issueCurrent);
  connect(reconcileBtn_, &QPushButton::clicked, this, &MainWindow::reconcileCurrent);
  connect(list_, &QListWidget::currentItemChanged, this, &MainWindow::onSelectionChanged);

  onSelectionChanged();
  fetchOrders();
}

QNetworkRequest MainWindow::req(const QString &path) const {
  QNetworkRequest r(QUrl(api_ + path));
  r.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
  r.setTransferTimeout(10000);
  return r;
}

QString MainWindow::currentId() const {
  auto *it = list_->currentItem();
  return it ? it->data(Qt::UserRole).toString() : QString();
}

void MainWindow::setState(const QString &text) { state_->setText(text); }

void MainWindow::setBusy(bool busy) {
  refreshBtn_->setDisabled(busy);
  reconcileBtn_->setDisabled(busy || currentId().isEmpty());
  // fail-closed: «Выдать» только для NEW; ISSUED и «Неизвестно» заблокированы
  issueBtn_->setDisabled(busy || currentId().isEmpty() ||
                         orders_.value(currentId()).status != "NEW");
}

void MainWindow::upsertRow(const KassaOrder &o) {
  orders_[o.id] = o;
  const QBrush stBrush = statusBrush(o.status);
  for (int i = 0; i < list_->count(); ++i) {
    auto *it = list_->item(i);
    if (it->data(Qt::UserRole).toString() == o.id) {
      it->setText(o.id + " — " + statusRu(o.status));
      it->setForeground(stBrush);
      return;
    }
  }
  auto *it = new QListWidgetItem(o.id + " — " + statusRu(o.status), list_);
  it->setData(Qt::UserRole, o.id);
  it->setForeground(stBrush);
}

void MainWindow::updateDetail() {
  const QString id = currentId();
  if (id.isEmpty() || !orders_.contains(id)) {
    detail_->setText("Выберите заказ");
    issueBtn_->setDisabled(true);
    reconcileBtn_->setDisabled(true);
    return;
  }
  const auto o = orders_.value(id);
  detail_->setTextFormat(Qt::RichText);
  QString st;
  if (o.status == "ISSUED")
    st = "<span style=\"color:#1a7f37\"><b>Выдан</b></span>";
  else if (o.status == "NEW")
    st = "Новый";
  else
    st = "Неизвестно";
  detail_->setText(QString("Заказ %1<br>Статус: %2<br>%3")
                       .arg(o.id.toHtmlEscaped(), st,
                            o.detail.toHtmlEscaped().replace("\n", "<br>")));
  const bool busy = fetching_ || reconciling_ || !pendingIssueId_.isEmpty();
  issueBtn_->setDisabled(busy || o.status != "NEW");
  reconcileBtn_->setDisabled(busy || id.isEmpty());
}

void MainWindow::onSelectionChanged() { updateDetail(); }

void MainWindow::fetchOrders() {
  if (fetching_ || reconciling_ || !pendingIssueId_.isEmpty()) return;
  fetching_ = true;
  setBusy(true);
  setState("загрузка списка…");
  QNetworkReply *rep = net_->get(req("/api/orders"));
  connect(rep, &QNetworkReply::finished, this, [this, rep] {
    rep->deleteLater();
    fetching_ = false;
    setBusy(false);
    if (classifyReply(rep) != HttpOutcome::Ok) {
      setState("нет связи с сервером: " + rep->errorString());
      updateDetail();
      return;
    }
    QList<ParsedOrder> parsed;
    if (!parseOrderList(rep->readAll(), &parsed)) {
      setState("некорректный ответ сервера — список не изменён");
      updateDetail();
      return;
    }
    const QString keep = currentId();
    list_->clear();
    orders_.clear();
    for (const auto &p : parsed) {
      upsertRow({p.id, p.status, p.detail});
    }
    if (!keep.isEmpty()) {
      for (int i = 0; i < list_->count(); ++i) {
        if (list_->item(i)->data(Qt::UserRole).toString() == keep) {
          list_->setCurrentRow(i);
          break;
        }
      }
    }
    setState(list_->count() == 0 ? "список пуст — импортируйте заказ в web" : "готово");
    updateDetail();
  });
}

void MainWindow::issueCurrent() {
  const QString id = currentId();
  if (id.isEmpty()) return;
  if (fetching_ || reconciling_ || !pendingIssueId_.isEmpty()) return;
  pendingIssueId_ = id;
  setBusy(true);
  setState("подтверждение не получено, запрос выполняется…");
  QString path = "/api/orders/" + encodedId(id) + "/issue";
  if (chaosBox_->isChecked()) path += "?chaos_drop=1";
  QNetworkReply *rep = net_->post(req(path), QByteArray());
  connect(rep, &QNetworkReply::finished, this, [this, rep, id] {
    rep->deleteLater();
    pendingIssueId_.clear();
    setBusy(false);
    const auto outcome = classifyReply(rep);
    if (outcome == HttpOutcome::NotFound) {
      setState("заказ не найден на сервере");
      updateDetail();
      return;
    }
    if (outcome != HttpOutcome::Ok) {
      setState("результат неизвестен — нажмите «Сверить»: " + rep->errorString());
      updateDetail();
      return;
    }
    IssueResult r;
    if (!parseIssueResult(rep->readAll(), &r)) {
      setState("результат неизвестен — нажмите «Сверить»: некорректный ответ сервера");
      updateDetail();
      return;
    }
    if (orders_.contains(id)) {
      auto o = orders_.value(id);
      o.status = "ISSUED";
      upsertRow(o);
    }
    if (currentId() == id) updateDetail();
    setState(r.result == "already_issued" ? "уже был выдан (already_issued)" : "выдан (issued)");
  });
}

void MainWindow::reconcileCurrent() {
  const QString id = currentId();
  if (id.isEmpty()) return;
  if (fetching_ || reconciling_ || !pendingIssueId_.isEmpty()) return;
  reconciling_ = true;
  setBusy(true);
  setState("сверка с сервером…");
  QNetworkReply *rep = net_->get(req("/api/orders/" + encodedId(id)));
  connect(rep, &QNetworkReply::finished, this, [this, rep, id] {
    rep->deleteLater();
    reconciling_ = false;
    setBusy(false);
    const auto outcome = classifyReply(rep);
    if (outcome == HttpOutcome::NotFound) {
      setState("заказ не найден на сервере");
      updateDetail();
      return;
    }
    if (outcome != HttpOutcome::Ok) {
      setState("нет связи с сервером: " + rep->errorString());
      updateDetail();
      return;
    }
    OrderDetail d;
    if (!parseOrderDetail(rep->readAll(), &d)) {
      setState("сверка не удалась: некорректный ответ сервера");
      updateDetail();
      return;
    }
    if (orders_.contains(id)) {
      auto o = orders_.value(id);
      o.status = d.status;
      o.detail = d.detail;
      upsertRow(o);
    }
    if (currentId() == id) updateDetail();
    if (!orders_.contains(id))
      setState("заказа нет в списке — обновите список");
    else
      setState("сверка: " + statusRu(orders_.value(id).status));
  });
}
