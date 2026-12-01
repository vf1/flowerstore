#include <QApplication>
#include <QCommandLineParser>

#include "MainWindow.h"

int main(int argc, char *argv[]) {
  QApplication app(argc, argv);
  QCommandLineParser p;
  p.addHelpOption();
  QCommandLineOption apiOpt("api", "API base URL", "url");
  p.addOption(apiOpt);
  p.process(app);

  QString api = p.value(apiOpt);
  if (api.isEmpty()) api = qEnvironmentVariable("API_URL", "http://localhost:8080");

  MainWindow w(api);
  w.show();
  return app.exec();
}
