// Character templates in the Asset Library (retargeting R1; plan section 10.6 item 2): a
// template-only native asset that holds one template and no objects.
#include "native_asset_controller.hpp"

#include "attribute_help.hpp"
#include "character_template_controls.hpp"
#include "product_dialog.hpp"
#include "window_header.hpp"
#include "vecto/application/native_asset.hpp"
#include "vecto/core/drawing_layer_commands.hpp"

#include <QtCore/QBuffer>
#include <stdexcept>
#include <QtCore/QSettings>
#include <QtGui/QFont>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QLineEdit>

namespace vecto::ui::windows {
namespace {

std::filesystem::path path_of(const QString& value) { return std::filesystem::path(value.toStdU16String()); }
QString text_of(const std::filesystem::path& value) { return QString::fromStdU16String(value.u16string()); }
QString text_of(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }
QString text_of(const std::string& value) { return text_of(std::string_view(value)); }

constexpr int kPreviewWidth = 512;
constexpr int kPreviewHeight = 320;

// The library card: the template's name and chains on a neutral card. A library preview is
// an image of the asset, so it keeps one look in every interface theme.
std::vector<std::uint8_t> template_preview(application::NativeAsset& asset, const std::filesystem::path&,
                                           std::stop_token) {
  const auto& templates = asset.document.character_templates.all();
  if (templates.empty()) throw std::runtime_error("The asset holds no character template");
  const auto& pattern = templates.front();
  QImage image(kPreviewWidth, kPreviewHeight, QImage::Format_ARGB32_Premultiplied);
  image.fill(QColor(0xf2, 0xf0, 0xeb));
  QPainter painter(&image);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setRenderHint(QPainter::TextAntialiasing);
  QFont title;
  title.setPixelSize(30);
  title.setBold(true);
  painter.setFont(title);
  painter.setPen(QColor(0x2b, 0x2a, 0x28));
  painter.drawText(QRect(28, 20, kPreviewWidth - 56, 44), Qt::AlignLeft | Qt::AlignVCenter,
                   painter.fontMetrics().elidedText(text_of(pattern.name), Qt::ElideRight, kPreviewWidth - 56));
  QFont line;
  line.setPixelSize(19);
  painter.setFont(line);
  // Two columns of five rows; past ten chains the last row says how many more there are.
  const auto count = pattern.chains.size();
  const std::size_t shown = count <= 10 ? count : 9;
  const int columns = count > 5 ? 2 : 1;
  const int column_width = (kPreviewWidth - 56) / columns;
  for (std::size_t i = 0; i < shown; ++i) {
    const int column = static_cast<int>(i) / 5;
    const int row = static_cast<int>(i) % 5;
    const QRect box(28 + column * column_width, 80 + row * 40, column_width - 12, 32);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0x5b, 0x8d, 0xd9));
    painter.drawRoundedRect(QRect(box.left(), box.top() + 9, 6, 14), 3, 3);
    painter.setPen(QColor(0x2b, 0x2a, 0x28));
    painter.drawText(box.adjusted(16, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter,
                     painter.fontMetrics().elidedText(text_of(pattern.chains[i].name), Qt::ElideRight,
                                                      box.width() - 16));
  }
  if (count > shown) {
    painter.setPen(QColor(0x6d, 0x6a, 0x64));
    painter.drawText(QRect(28 + column_width, 80 + 4 * 40, column_width - 12, 32), Qt::AlignLeft | Qt::AlignVCenter,
                     QStringLiteral("+%1 more").arg(count - shown));
  }
  painter.end();
  QByteArray bytes;
  QBuffer buffer(&bytes);
  buffer.open(QIODevice::WriteOnly);
  if (!image.save(&buffer, "PNG")) throw std::runtime_error("The template preview could not be drawn");
  return std::vector<std::uint8_t>(bytes.begin(), bytes.end());
}

}  // namespace

void NativeAssetController::save_character_template(const core::Uuid& id) {
  if (busy_) {
    if (status_) status_(QStringLiteral("Finish or cancel the current asset operation"));
    return;
  }
  if (!editor_.session.document_open() || editor_.session.transaction_active() || editor_.session.text_edit()) {
    if (status_) status_(QStringLiteral("Finish the current edit before saving to the library"));
    return;
  }
  const auto* pattern = editor_.session.document().character_templates.find(id);
  if (!pattern) {
    if (status_) status_(QStringLiteral("The template no longer exists"));
    return;
  }
  auto saved = *pattern;
  QDialog dialog(widget_);
  dialog.setObjectName(QStringLiteral("AssetTemplateSaveDialog"));
  dialog.setWindowTitle(QStringLiteral("Export Template to Asset Library"));
  dialog.setMinimumWidth(420);
  auto* layout = new QFormLayout(&dialog);
  // Libraries are created in the Assets panel (Folder options › New Library…); the last choice is remembered.
  auto* library = new QComboBox(&dialog);
  library->setObjectName(QStringLiteral("AssetNativeLibrary"));
  bind_attribute_help(library, QStringLiteral("library.save.library"));
  const auto remembered = QSettings().value(QStringLiteral("assets/save_library")).toString();
  for (const auto& [label, folder] : libraries_ ? libraries_() : std::vector<std::pair<QString, std::filesystem::path>>{}) {
    library->addItem(label, text_of(folder));
    if (text_of(folder) == remembered) library->setCurrentIndex(library->count() - 1);
  }
  layout->addRow(QStringLiteral("Library"), library);
  auto* name = new QLineEdit(text_of(saved.name), &dialog);
  name->setObjectName(QStringLiteral("AssetNativeName"));
  layout->addRow(QStringLiteral("Name"), name);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
  layout->addRow(buttons);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  install_title_bar(dialog, {}, true);
  if (dialog.exec() != QDialog::Accepted) return;
  const auto target = path_of(library->currentData().toString());
  if (target.empty()) {
    if (status_) status_(QStringLiteral("Create a library in the Assets panel first"));
    return;
  }
  QSettings().setValue(QStringLiteral("assets/save_library"), library->currentData().toString());
  const auto asset_name = name->text().trimmed().toStdString();
  // The asset's document holds only the template; it keeps its own name for the document it goes to.
  application::NativeAsset asset{core::Document::make_new(), {}};
  asset.info.source_document = editor_.session.document().id();
  asset.info.source_artboard = asset.document.artboard().id;
  asset.info.preview_bounds = {0, 0, double(kPreviewWidth), double(kPreviewHeight)};
  if (!asset.document.character_templates.set(std::move(saved))) {
    if (status_) status_(QStringLiteral("The template could not be prepared for the library"));
    return;
  }
  application::AssetOrganization organization;
  organization.tags = {"Character Template"};
  std::vector<std::string> categories{"Characters"};
  try {
    application::validate_asset_metadata(organization, categories);
  } catch (const std::exception& error) {
    if (status_) status_(QString::fromUtf8(error.what()));
    return;
  }
  name_ = QString::fromStdString(asset_name);
  saving_ = true;
  begin(QStringLiteral("Saving the character template…"));
  worker_ = std::jthread([this, asset = std::move(asset), target, asset_name, organization = std::move(organization),
                          categories = std::move(categories)](std::stop_token stop) mutable {
    Result result;
    result.library = target;
    try {
      result.prepared = application::AssetLibrary(target).prepare_selection(std::move(asset), asset_name, organization,
                                                                            categories, template_preview, stop);
    } catch (const std::exception& error) {
      result.error = QString::fromUtf8(error.what());
    }
    std::lock_guard lock(mutex_);
    result_ = std::move(result);
  });
}

void NativeAssetController::add_character_template(const application::LibraryAsset& asset) {
  if (busy_ || !editor_.session.document_open() || editor_.session.transaction_active() || editor_.session.text_edit()) {
    if (status_) status_(QStringLiteral("Finish the current edit or asset operation before adding a template"));
    return;
  }
  name_ = QString::fromStdString(asset.name);
  saving_ = false;
  adding_template_ = true;
  begin(QStringLiteral("Reading the character template…"));
  worker_ = std::jthread([this, file = asset.file](std::stop_token) {
    Result result;
    try {
      result.asset = application::read_native_asset(file);
    } catch (const std::exception& error) {
      result.error = QString::fromUtf8(error.what());
    }
    std::lock_guard lock(mutex_);
    result_ = std::move(result);
  });
}

core::ActionResult NativeAssetController::apply_character_template(const application::NativeAsset& asset) {
  const auto& templates = asset.document.character_templates.all();
  if (templates.empty()) return {false, "This library asset holds no character template"};
  core::Uuid added;
  auto result = editor_.drawing_layers.add_character_template(templates.front(), &added);
  if (!result.ok) return result;
  // With a part of a defined character selected, the template's suggestion waits for Accept.
  const auto& document = editor_.session.document();
  const auto* pattern = document.character_templates.find(added);
  // The status names the template as stored: a taken name gets a number ("Humanoid 2").
  if (pattern) name_ = text_of(pattern->name);
  for (const auto& id : editor_.session.selection().ordered) {
    const auto* definition = document.characters.containing(id);
    if (!definition || !pattern) continue;
    suggest_character_from_template(editor_, definition->owner, *pattern);
    break;
  }
  return result;
}

}  // namespace vecto::ui::windows
