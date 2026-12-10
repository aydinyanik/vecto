// Python SDK-3 (docs/slices/API-034-python-sdk-stubs-docs.md): writes the desktop's read-only `catalog` reply
// headlessly (no window, no display) so `tools/python_sdk_stubs.py` can snapshot it for the SDK stubs and the MkDocs
// class reference. It runs the same `type_catalog()` the automation server answers with: one source of truth.
#include "ui/desktop/automation_catalog.hpp"

#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QString>
#include <cstdio>

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fputs("usage: vecto-sdk-catalog <output.json>\n", stderr);
    return 2;
  }
  const auto bytes = QJsonDocument(vecto_desktop::automation::type_catalog()).toJson(QJsonDocument::Compact);
  QFile file(QString::fromLocal8Bit(argv[1]));
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(bytes) != bytes.size()) {
    std::fprintf(stderr, "vecto-sdk-catalog: cannot write %s\n", argv[1]);
    return 1;
  }
  return 0;
}
