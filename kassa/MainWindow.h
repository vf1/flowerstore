#pragma once

#include <QMainWindow>
#include <QMap>
#include <QNetworkAccessManager>

class QListWidget;
class QLabel;
class QPushButton;
class QCheckBox;
class QListWidgetItem;

struct KassaOrder {
  QString id;
  QString status; // NEW | ISSUED
  QString detail; // "sku × qty name" lines
};

// Закрытое окно = состояние на сервере; список правится по id из ответа,
// детали — только если выбран тот же заказ.
class MainWindow : public QMainWindow {
  Q_OBJECT
 public:
  explicit MainWindow(const QString &apiBase, QWidget *parent = nullptr);

 private slots:
  void fetchOrders();
  void issueCurrent();
  void reconcileCurrent();
  void onSelectionChanged();

 private:
  void setState(const QString &text);
  void setBusy(bool busy);
  void updateDetail();
  void upsertRow(const KassaOrder &o);
  QString currentId() const;
  QNetworkRequest req(const QString &path) const;

  QString api_;
  QNetworkAccessManager *net_;
  QMap<QString, KassaOrder> orders_;
  QString pendingIssueId_;
  bool fetching_ = false;
  bool reconciling_ = false;

  QListWidget *list_;
  QLabel *detail_;
  QLabel *state_;
  QPushButton *refreshBtn_;
  QPushButton *issueBtn_;
  QPushButton *reconcileBtn_;
  QCheckBox *chaosBox_;
};
