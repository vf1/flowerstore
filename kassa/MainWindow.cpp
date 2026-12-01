#include "MainWindow.h"

#include <QCheckBox>
#include <QColor>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListWidget>
#include <QLabel>
#include <QNetworkReply>
#include <QPushButton>
#include <QSplitter>
#include <QVBoxLayout>
#include <QWidget>

namespace {

QString statusRu(const QString &s) { return s == "ISSUED" ? "Выдан" : "Новый"; }

QString formatItems(const QJsonValue &items) {
  if (!items.isArray()) return QString();
  QStringList lines;
  for (const auto &v : items.toArray()) {
    const auto o = v.toObject();
    lines << QString("%1 × %2 — %3")
                 .arg(o.value("sku").toString(), o.value("qty").toVariant().toString(),
                      o.value("name").toString());
  }
  return lines.join("\n");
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
  issueBtn_->setDisabled(busy || currentId().isEmpty() ||
                         orders_.value(currentId()).status != "NEW");
}

void MainWindow::upsertRow(const KassaOrder &o) {
  orders_[o.id] = o;
  const QBrush stBrush = o.status == "ISSUED" ? QBrush(QColor(0x1a, 0x7f, 0x37)) : QBrush();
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
  const QString st = o.status == "ISSUED"
                         ? "<span style=\"color:#1a7f37\"><b>Выдан</b></span>"
                         : "Новый";
  detail_->setText(QString("Заказ %1<br>Статус: %2<br>%3")
                       .arg(o.id.toHtmlEscaped(), st,
                            o.detail.toHtmlEscaped().replace("\n", "<br>")));
  const bool busy = !pendingIssueId_.isEmpty();
  issueBtn_->setDisabled(busy || o.status != "NEW");
  reconcileBtn_->setDisabled(busy || id.isEmpty());
}

void MainWindow::onSelectionChanged() { updateDetail(); }

void MainWindow::fetchOrders() {
  setBusy(true);
  setState("загрузка списка…");
  QNetworkReply *rep = net_->get(req("/api/orders"));
  connect(rep, &QNetworkReply::finished, this, [this, rep] {
    rep->deleteLater();
    setBusy(false);
    if (rep->error() != QNetworkReply::NoError) {
      setState("нет связи с сервером: " + rep->errorString());
      updateDetail();
      return;
    }
    const auto doc = QJsonDocument::fromJson(rep->readAll());
    const auto arr = doc.object().value("orders").toArray();
    const QString keep = currentId();
    list_->clear();
    orders_.clear();
    for (const auto &v : arr) {
      const auto o = v.toObject();
      upsertRow({o.value("id").toString(), o.value("status").toString(),
                 formatItems(o.value("items"))});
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
  pendingIssueId_ = id;
  setBusy(true);
  setState("подтверждение не получено, запрос выполняется…");
  QString path = "/api/orders/" + QUrl::toPercentEncoding(id) + "/issue";
  if (chaosBox_->isChecked()) path += "?chaos_drop=1";
  QNetworkReply *rep = net_->post(req(path), QByteArray());
  connect(rep, &QNetworkReply::finished, this, [this, rep, id] {
    rep->deleteLater();
    pendingIssueId_.clear();
    setBusy(false);
    if (rep->error() != QNetworkReply::NoError) {
      setState("результат неизвестен — нажмите «Сверить»: " + rep->errorString());
      updateDetail();
      return;
    }
    const auto obj = QJsonDocument::fromJson(rep->readAll()).object();
    const QString result = obj.value("result").toString();
    if (orders_.contains(id)) {
      auto o = orders_.value(id);
      o.status = obj.value("status").toString("ISSUED");
      upsertRow(o);
    }
    if (currentId() == id) updateDetail();
    setState(result == "already_issued" ? "уже был выдан (already_issued)" : "выдан (issued)");
  });
}

void MainWindow::reconcileCurrent() {
  const QString id = currentId();
  if (id.isEmpty()) return;
  setState("сверка с сервером…");
  QNetworkReply *rep = net_->get(req("/api/orders/" + QUrl::toPercentEncoding(id)));
  connect(rep, &QNetworkReply::finished, this, [this, rep, id] {
    rep->deleteLater();
    if (rep->error() != QNetworkReply::NoError) {
      setState("нет связи с сервером: " + rep->errorString());
      return;
    }
    const auto obj = QJsonDocument::fromJson(rep->readAll()).object();
    if (orders_.contains(id)) {
      auto o = orders_.value(id);
      o.status = obj.value("status").toString(o.status);
      o.detail = formatItems(obj.value("items"));
      upsertRow(o);
    }
    if (currentId() == id) updateDetail();
    setState("сверка: " + statusRu(orders_.value(id).status));
  });
}
