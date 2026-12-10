// Included inside GenerateControls. Rows persist through animation and mode
// changes; visibility is transient UI state, never a change to authored intent.
struct CircleRow { QFormLayout* form; int row; std::string property; };
std::vector<CircleRow> circle_rows_;
QPointer<CollapsibleAttributeSection> circle_sources_;
static int circle_rank(std::string_view id);
static QString circle_tooltip(std::string_view id);
void refresh_circle_visibility(const std::vector<core::PropertyDescriptor>& descriptors);
void build_circle_controls(const std::vector<core::PropertyDescriptor>& descriptors);
