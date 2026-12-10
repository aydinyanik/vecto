#include "vecto/application/asset_packs.hpp"

namespace vecto::application {
std::span<const IconPackSource> icon_pack_sources() {
  static constexpr IconPackSource sources[]{
      {"bootstrap", "Bootstrap Icons", "https://icons.getbootstrap.com/", "https://github.com/twbs/icons", "MIT", "", ""},
      {"carbon", "Carbon Icons", "https://carbondesignsystem.com/guidelines/icons/library/", "https://github.com/carbon-design-system/carbon", "Apache-2.0", "@carbon/icons", "Apache-2.0"},
      {"fluent", "Fluent UI", "https://fluent2.microsoft.design/iconography", "https://github.com/microsoft/fluentui-system-icons", "MIT", "@fluentui/svg-icons", "MIT"},
      {"font-awesome", "Font Awesome Free", "https://fontawesome.com/", "https://github.com/FortAwesome/Font-Awesome", "CC-BY-4.0 (artwork); OFL-1.1; MIT", "@fortawesome/fontawesome-free", "(CC-BY-4.0 AND OFL-1.1 AND MIT)"},
      {"framework7", "Framework7", "https://framework7.io/icons/", "https://github.com/framework7io/framework7-icons", "MIT", "framework7-icons", "MIT"},
      {"health", "Health Icons", "https://healthicons.org/", "https://github.com/resolvetosavelives/healthicons", "MIT", "healthicons", "MIT"},
      {"hero", "Hero Icons", "https://heroicons.com/", "https://github.com/tailwindlabs/heroicons", "MIT", "heroicons", "MIT"},
      {"huge", "Hugeicons Core Free", "https://hugeicons.com/", "https://github.com/hugeicons/hugeicons", "MIT (core-free-icons)", "@hugeicons/core-free-icons", "MIT"},
      {"iconoir", "Iconoir", "https://iconoir.com/", "https://github.com/iconoir-icons/iconoir", "MIT", "iconoir", "MIT"},
      {"iconpark", "IconPark", "https://iconpark.oceanengine.com/", "https://github.com/bytedance/IconPark", "Apache-2.0", "@icon-park/svg", "Apache-2.0"},
      {"ion", "Ionicons", "https://ionic.io/ionicons", "https://github.com/ionic-team/ionicons", "MIT", "ionicons", "MIT"},
      {"lucide", "Lucide", "https://lucide.dev/", "https://github.com/lucide-icons/lucide", "ISC", "lucide-static", "ISC"},
      {"material-design", "Material Design Icons", "https://pictogrammers.com/library/mdi/", "https://github.com/Templarian/MaterialDesign", "Apache-2.0", "@mdi/svg", "Apache-2.0"},
      {"mingcute", "MingCute Icon", "https://www.mingcute.com/", "https://github.com/Richard9394/MingCute", "Apache-2.0", "mingcute_icon", "Apache 2.0"},
      {"mynaui", "MynaUI Icons", "https://mynaui.com/icons", "https://github.com/praveenjuge/mynaui-icons", "MIT", "@mynaui/icons", "MIT"},
      {"phosphor", "Phosphor Icons", "https://phosphoricons.com/", "https://github.com/phosphor-icons/core", "MIT", "@phosphor-icons/core", "MIT"},
      {"tabler", "Tabler Icons", "https://tabler.io/icons", "https://github.com/tabler/tabler-icons", "MIT", "@tabler/icons", "MIT"},
      {"themify", "Themify Icons", "https://themify.me/themify-icons", "https://themify.me/themify-icons", "OFL-1.1 (artwork); MIT (code)", "", ""},
      {"typicons", "Typicons", "https://www.s-ings.com/typicons/", "https://github.com/stephenhutchings/typicons.font", "CC-BY-SA-4.0 (artwork); OFL-1.1", "typicons.font", "(CC-BY-SA and SIL)"},
  };
  return sources;
}
}  // namespace vecto::application
