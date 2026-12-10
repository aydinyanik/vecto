# Editing attributes

## Values and multiple selections

Inspectors show the properties of your current selection. A mixed value means
the selected items have different values. Editing an available field applies
that edit to the eligible items in the selection.

Numeric fields accept typed values and support dragging to adjust the value.
Hover a field to read what it does and how to use it. The same description appears
under that attribute on its help page. Some controls are available only for
particular object types or modes.

## Right-click menus

Right-click the field or its associated label to open its menu. Text fields keep
their normal clipboard commands. Where supported, **Reset to Default** restores
the field through its normal editing path. Reset is undoable.

**Help** opens the local reference for that attribute. If you have a pending
field edit, the menu finishes that edit before opening the browser. Help itself
does not create a document edit.

## Animation

Eligible authored fields expose an **Animation** submenu. Use the actions offered
there to key or manage the property's animation. The available actions depend
on the property and selection; a field without animation actions is not made
animatable by appearing in the reference.

Orange field feedback indicates animation state. Normal edits to an active
track, Auto Key, and disabled tracks follow the same property-editing rules as
the inspector. Boolean and mode keys use discrete steps.
