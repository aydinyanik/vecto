#include "slice003_controls.hpp"

namespace vecto::ui::windows {
void Slice003Controls::setup_fit_curve(const std::function<std::optional<core::Uuid>(QPoint)>& object_at) {
  fit_boundary_=reference_picker(core::kFitCurveBoundary,QStringLiteral("Boundary"),object_at);
  fit_boundary_->setLabels(QStringLiteral("Boundary"),QStringLiteral("Unassigned"),
      QStringLiteral("Pick a Curve, primitive or modifier producing one simple closed outline without holes. The evaluated result includes its deformers, is read in modifier-local coordinates and split into four sides. Invalid boundaries pass through."),
      QStringLiteral("Clear boundary"));
  fit_boundary_label_=new QLabel(QStringLiteral("Boundary"),this);fit_boundary_label_->setBuddy(fit_boundary_);
  const core::FitCurveIntent defaults;
  const auto number=[&](QString label,std::string_view id,double initial,QString help) {
    auto* field=spin(std::move(label),id,initial);advanced_fields_.emplace_back(std::string(id),field);
    field->setToolTip(help);field->editor()->setAccessibleDescription(help);
  };
  number(QStringLiteral("Strength"),core::kFitCurveStrength,defaults.strength,
      QStringLiteral("Blend the source with the fitted map. Only uniform 100% preserves the fold-free fit and containment guarantee (within curve tolerance). Partial or field-varying strength can overlap or leave the boundary. Fields sample incoming positions; Value replaces the percentage, Mask scales it."));
  number(QStringLiteral("Shape Preservation"),core::kFitCurvePreservation,defaults.preservation,
      QStringLiteral("Increase the preference for local shape and size at the overall fit scale, while keeping all four boundary sides fixed. Fields weight this preference across the undeformed cage. The solver balances these regions together and checks for folds; this is not a position lock."));
  number(QStringLiteral("Boundary Offset"),core::kFitCurveOffset,defaults.offset,
      QStringLiteral("Rotate all four cutting points around the boundary, measured in turns. Top/bottom receive Width / (2 × (Width + Height)) of the perimeter; left/right receive Height / (2 × (Width + Height)). Zero centers the top side on the uppermost boundary."));
  number(QStringLiteral("Boundary Smoothing"),core::kFitCurveSmoothing,defaults.smoothing,
      QStringLiteral("Fit a smooth evaluated outline before splitting it into four sides. The amount is the curve-fitting distance in modifier-local units. Zero follows the boundary at canonical curve precision. Larger values remove small backtracking corners and detail; the fitted geometry follows the smoothed outline."));
  fit_auto_cage_=new MixedStateCheckBox(QStringLiteral("Auto Source Cage"),cage_section_->content());
  fit_auto_cage_->setToolTip(QStringLiteral("Fit the combined bounds of all inputs. Off uses the modifier's Width and Height, starting at its local origin. Inputs outside a manual cage pass through. The fit applies to vector geometry, not stroke thickness."));
  fit_auto_cage_->setAccessibleDescription(fit_auto_cage_->toolTip());
}
} // namespace vecto::ui::windows
