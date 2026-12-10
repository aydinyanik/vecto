#include "aperture_preset_combo.hpp"

#include "vecto/core/lens_blur_presets.hpp"

#include <QtCore/QPointer>
#include <QtCore/QThreadPool>
#include <QtCore/QtMath>
#include <QtGui/QIcon>
#include <QtGui/QImage>
#include <QtGui/QPixmap>
#include <QtWidgets/QApplication>
#include <QtWidgets/QComboBox>

#include <cstddef>
#include <utility>
#include <vector>

namespace vecto::ui {

QComboBox* make_aperture_preset_combo(QWidget* parent, const QString& object_name) {
  auto* combo = new QComboBox(parent);
  combo->setObjectName(object_name);
  combo->setAccessibleName(QStringLiteral("Create editable aperture preset"));
  combo->addItem(QStringLiteral("Choose aperture preset…"));
  for (const auto name : core::lens_blur_preset_names) {
    combo->addItem(QString::fromUtf8(name.data(), qsizetype(name.size())));
  }
  combo->setIconSize({48, 48});
  // The previews are 512 px masks shown as 48 px icons. Decoding them on the UI
  // thread stalls it for ~30 ms, so a worker decodes and downsizes them.
  const int side = qCeil(48 * qApp->devicePixelRatio());
  QThreadPool::globalInstance()->start([target = QPointer<QComboBox>(combo), side] {
    std::vector<QImage> previews;
    for (std::size_t i = 0; i < core::lens_blur_preset_names.size(); ++i) {
      previews.push_back(QImage(QStringLiteral(":/vecto/lens/%1.png").arg(i))
                             .scaled(side, side, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    QMetaObject::invokeMethod(QCoreApplication::instance(), [target, previews = std::move(previews)] {
      if (!target) {
        return;
      }
      for (std::size_t i = 0; i < previews.size(); ++i) {
        target->setItemIcon(int(i) + 1, QIcon(QPixmap::fromImage(previews[i])));
      }
    });
  });
  return combo;
}

}  // namespace vecto::ui
