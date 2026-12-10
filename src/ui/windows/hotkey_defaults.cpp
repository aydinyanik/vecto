#include "hotkey_preferences.hpp"

namespace vecto::ui::windows {

HotkeyPreferences::HotkeyPreferences() {
  const auto key = [this](const char* id, const char* title, const char* category, HotkeyScope scope,
                         QKeySequence sequence, const char* description = "") {
    HotkeyBinding value;
    if (!sequence.isEmpty()) { value.key = sequence[0].key(); value.modifiers = sequence[0].keyboardModifiers(); }
    add({QString::fromLatin1(id), QString::fromUtf8(title), QString::fromLatin1(category),
         QString::fromUtf8(description), scope, value});
  };
  const auto tool = [&](const char* id, const char* title, const char* shortcut, const char* description = "Activate this tool outside text fields.") {
    key(id, title, "Tools", HotkeyScope::tools, QKeySequence(QString::fromLatin1(shortcut)), description);
  };
  key("ObjectManagerAddMask", "Add Mask", "Objects", HotkeyScope::tools, QKeySequence("Ctrl+Shift+N"),
      "Attach an empty Mask and pick its source with a live preview. Escape leaves it unassigned.");
  tool("MoveTool", "Move / Select", "V", "Tap to select the Move tool. Hold and drag to move temporarily without leaving the current tool. On a 3D object, tap again to show the move, rotate and scale gizmos together.");
  tool("ScaleTool", "Scale Selection", "S", "Tap to keep Scale active, or hold and drag temporarily. Right/up enlarges uniformly using Shape dimensions or Transform scale; left/down shrinks. On a 3D object, tap shows the Scale gizmo and hold-and-drag scales X, Y and Z together. Escape cancels.");
  tool("RotateTool", "Rotate Selection", "R", "Tap to keep Rotate active, or hold and drag temporarily. Right/up adds rotation to the starting angle; left/down subtracts. On a 3D object, tap shows the Rotate gizmo and hold-and-drag turns about the view axis (screen space). Escape cancels.");
  tool("ZoomTool", "Zoom", "Z", "Tap to keep Zoom active, or hold and drag temporarily. Right/up zooms in around the pressed point; left/down zooms out. Escape cancels.");
  tool("PaintBrushTool", "Paint Brush", "B");
  key("ColorSetNext", "Next Color in Set", "Tools", HotkeyScope::tools, QKeySequence(Qt::Key_X),
      "Paint Brush: paint with the next color of the current Color Set. From the loose color, return to the set.");
  key("ColorSetPrevious", "Previous Color in Set", "Tools", HotkeyScope::tools, QKeySequence(Qt::SHIFT | Qt::Key_X),
      "Paint Brush: paint with the previous color of the current Color Set. From the loose color, return to the set.");
  key("ProtectAlpha", "Protect Alpha", "Tools", HotkeyScope::tools, QKeySequence(Qt::Key_Slash),
      "Turn Protect Alpha on or off for the selected Paint Layers and Drawing Layers: painting, fills and "
      "effects then change only the color of pixels that already show, never their transparency.");
  tool("BlendTool", "Blend", "W");
  key("SpatialGizmoSpace", "Gizmo World / Local", "3D Tools", HotkeyScope::spatial, QKeySequence(Qt::Key_W),
      "While a 3D object's move, rotate or scale gizmo is on the canvas, switch its handles between World axes "
      "(the artboard's X, Y and Z) and Local axes (the active object's own). Everywhere else the key keeps its "
      "2D tool (Blend by default).");
  tool("ShapeFlyoutTool", "Create Current Shape", "U");
  tool("NodeTool", "Node", "A");
  tool("CornerTool", "Live Corner", "");
  tool("PenTool", "Pen", "P");
  tool("PencilTool", "Pencil", "N");
  tool("BlobBrushTool", "Blob Brush", "Shift+B");
  tool("KnifeTool", "Knife", "Shift+K");
  tool("StrokeWidthTool", "Stroke Width", "Shift+W");
  tool("TwirlTool", "Twirl", "");
  tool("PixelSelectTool", "Pixel Select", "M");
  key("QuickMask", "Quick Mask / Field Heat Map", "Tools", HotkeyScope::tools, QKeySequence(Qt::Key_Q),
      "Toggle the Field Heat Map when a Field is selected. Otherwise show the pixel selection as a red overlay and paint it with the Paint Brush; press again to leave.");
  tool("GradientTool", "Gradient", "G");
  tool("FillTool", "Fill", "Shift+G");
  tool("TextTool", "Text", "T");
  tool("ArtisticTextTool", "Artistic Text on Curve", "Shift+T");
  tool("ShapeBuilderTool", "Shape Builder", "Shift+M");
  key("UndoMenuAction", "Undo", "Edit", HotkeyScope::application, QKeySequence::Undo);
  key("RedoMenuAction", "Redo", "Edit", HotkeyScope::application, QKeySequence(QStringLiteral("Ctrl+Shift+Z")));
  key("CommandSearch", "Search Commands", "Application", HotkeyScope::application, QKeySequence(QStringLiteral("Ctrl+K")));
  key("FxStagePreviewFlip", "Flip A/B", "FX", HotkeyScope::stage_preview, QKeySequence(Qt::Key_X),
      "While an FX stage A/B comparison is open, switch the full view between A and B. From Wipe or Difference "
      "the first tap shows A. Without a comparison the key keeps its tool binding.");
  key("timelinePlay", "Play / Pause", "Playback", HotkeyScope::application, QKeySequence(Qt::Key_Space),
      "Tap to play or pause. Hold to preview: on release the playhead returns to the frame where playback started.");
  key("timelinePlayReverse", "Play in Reverse", "Playback", HotkeyScope::application,
      QKeySequence(QStringLiteral("Shift+Space")),
      "Tap to play backward from the playhead or pause. Hold to preview backward: on release the playhead "
      "returns to the frame where playback started.");
  key("timelinePlayToNextKey", "Play to Next Key", "Playback", HotkeyScope::application,
      QKeySequence(QStringLiteral("Ctrl+Space")),
      "Play forward and stop on the next key shown in the timeline (the selected objects' keys by default). "
      "Without a later key, play to the range end.");
  key("timelinePlayToPreviousKey", "Play to Previous Key", "Playback", HotkeyScope::application,
      QKeySequence(QStringLiteral("Ctrl+Shift+Space")),
      "Play backward and stop on the previous key shown in the timeline (the selected objects' keys by default). "
      "Without an earlier key, play back to the range start.");
  key("timelineAddMarker", "Add Marker", "Playback", HotkeyScope::timeline, QKeySequence(Qt::Key_M),
      "With the timeline focused, add a marker at the playhead.");
  key("timelinePreviousMarker", "Previous Marker", "Playback", HotkeyScope::application, QKeySequence(QStringLiteral("Ctrl+Shift+Left")),
      "With the timeline focused, move the playhead to the previous marker.");
  key("timelineNextMarker", "Next Marker", "Playback", HotkeyScope::application, QKeySequence(QStringLiteral("Ctrl+Shift+Right")),
      "With the timeline focused, move the playhead to the next marker.");
  key("DeleteObjectsMenuAction", "Delete", "Edit", HotkeyScope::application, QKeySequence::Delete);
  key("FrameSelected", "Frame Selected", "Canvas Navigation", HotkeyScope::application, QKeySequence(Qt::Key_F));
  key("ZoomFitCanvas", "Zoom to Fit Canvas", "Canvas Navigation", HotkeyScope::application, QKeySequence(QStringLiteral("Ctrl+0")));
  key("Zoom100", "Zoom to 100%", "Canvas Navigation", HotkeyScope::application, QKeySequence(QStringLiteral("Ctrl+1")));
  key("CanvasZoomIn", "Zoom In", "Canvas Navigation", HotkeyScope::application, QKeySequence(QStringLiteral("Ctrl+=")));
  key("CanvasZoomOut", "Zoom Out", "Canvas Navigation", HotkeyScope::application, QKeySequence(QStringLiteral("Ctrl+-")));
  key("PerspectiveNextPlane", "Next Perspective Plane", "Canvas Navigation", HotkeyScope::application, QKeySequence(QStringLiteral("Ctrl+Alt+P")));
  key("PerspectivePreviousPlane", "Previous Perspective Plane", "Canvas Navigation", HotkeyScope::application, QKeySequence(QStringLiteral("Ctrl+Alt+Shift+P")));
  const auto gesture = [this](const char* id, const char* title, const char* category, HotkeyScope scope,
                             HotkeyTrigger trigger, const char* description) {
    add({QString::fromLatin1(id), QString::fromUtf8(title), QString::fromLatin1(category),
         QString::fromUtf8(description), scope, {0, Qt::NoModifier, trigger}});
  };
  gesture("CanvasPan", "Pan Canvas", "Canvas Navigation", HotkeyScope::canvas, HotkeyTrigger::middle_drag,
      "Drag to move the 2D canvas. For Space + left-drag, choose Left drag and record Space. This does not change artwork.");
  add({QStringLiteral("CanvasRotate"), QStringLiteral("Rotate View"), QStringLiteral("Canvas Navigation"),
       QStringLiteral("Drag around the canvas center to turn the 2D view, for example with a pen side button. "
                      "Ctrl snaps to 15 degrees; Escape restores the angle. This does not change artwork."),
       HotkeyScope::canvas, {0, Qt::ShiftModifier, HotkeyTrigger::middle_drag}});
  gesture("CanvasZoom", "Zoom Canvas", "Canvas Navigation", HotkeyScope::canvas, HotkeyTrigger::wheel,
      "Scroll to zoom in Edit mode, including the 3D orientation control. Optionally require a held key or modifier.");
  gesture("CameraLook", "Orbit / Look Around", "3D Navigation", HotkeyScope::camera, HotkeyTrigger::left_drag,
      "In Orbit mode, orbit around artwork. In Fly mode, turn the camera. Choose the mode from the camera navigation menu.");
  gesture("CameraPan", "Pan Camera", "3D Navigation", HotkeyScope::camera, HotkeyTrigger::middle_drag,
      "Drag to move the camera sideways in Orbit or Fly mode.");
  gesture("CameraDolly", "Dolly Camera", "3D Navigation", HotkeyScope::camera, HotkeyTrigger::wheel,
      "Scroll to move closer or farther in Orbit or Fly mode. Optionally require a held key or modifier.");
  add({QStringLiteral("NavigateKeyPan"), QStringLiteral("Pan View (Held Key)"), QStringLiteral("3D Navigation"),
       QStringLiteral("Hold the key and left-drag in a 3D viewport to move the view sideways, as in Cinema 4D. "
                      "Works in every camera mode and with any tool. Over the timeline or curve editor it pans the keys."),
       HotkeyScope::canvas, {Qt::Key_1, Qt::NoModifier, HotkeyTrigger::left_drag}});
  add({QStringLiteral("NavigateKeyDolly"), QStringLiteral("Dolly View (Held Key)"), QStringLiteral("3D Navigation"),
       QStringLiteral("Hold the key and left-drag in a 3D viewport to move closer (right or up) or farther (left or down), "
                      "as in Cinema 4D. The pressed point sets the target. Over the timeline it zooms time; over the curve "
                      "editor it zooms time and values."),
       HotkeyScope::canvas, {Qt::Key_2, Qt::NoModifier, HotkeyTrigger::left_drag}});
  add({QStringLiteral("NavigateKeyOrbit"), QStringLiteral("Orbit View (Held Key)"), QStringLiteral("3D Navigation"),
       QStringLiteral("Hold the key and left-drag in a 3D viewport to orbit, as in Cinema 4D. The view turns around the "
                      "pressed point on the artwork; pressing empty space reuses the last framed pivot. Over the curve editor "
                      "it zooms time only."),
       HotkeyScope::canvas, {Qt::Key_3, Qt::NoModifier, HotkeyTrigger::left_drag}});
  key("CameraForward", "Fly Forward", "3D Navigation", HotkeyScope::fly, QKeySequence(Qt::Key_W), "Hold to move forward in Fly mode.");
  key("CameraBackward", "Fly Backward", "3D Navigation", HotkeyScope::fly, QKeySequence(Qt::Key_S), "Hold to move backward in Fly mode.");
  key("CameraLeft", "Fly Left", "3D Navigation", HotkeyScope::fly, QKeySequence(Qt::Key_A), "Hold to move left in Fly mode.");
  key("CameraRight", "Fly Right", "3D Navigation", HotkeyScope::fly, QKeySequence(Qt::Key_D), "Hold to move right in Fly mode.");

  const auto command = [&](const char* id, const char* title, const char* category,
                           HotkeyScope scope, const char* shortcut, const char* description) {
    key(id, title, category, scope, QKeySequence(QString::fromLatin1(shortcut)), description);
  };
  command("ObjectManagerFoldRows", "Fold Selected", "Hierarchy", HotkeyScope::object_manager, "Left",
          "Fold selected rows, preserving nested fold states.");
  command("ObjectManagerUnfoldRows", "Unfold Selected", "Hierarchy", HotkeyScope::object_manager, "Right",
          "Unfold selected rows, preserving nested fold states.");
  command("ObjectManagerFoldSelected", "Fold Selected Hierarchies", "Hierarchy", HotkeyScope::object_manager, "Alt+Left",
          "Fold selected object and artboard hierarchies recursively, preserving independent Style and FX disclosure.");
  command("ObjectManagerUnfoldSelected", "Unfold Selected Hierarchies", "Hierarchy", HotkeyScope::object_manager, "Alt+Right",
          "Unfold selected object and artboard hierarchies recursively, preserving independent Style and FX disclosure.");
  command("ObjectManagerFoldAll", "Fold All", "Hierarchy", HotkeyScope::object_manager, "Ctrl+Alt+Left",
          "Fold all object and artboard hierarchies, preserving independent Style and FX disclosure.");
  command("ObjectManagerUnfoldAll", "Unfold All", "Hierarchy", HotkeyScope::object_manager, "Ctrl+Alt+Right",
          "Unfold all object and artboard hierarchies, preserving independent Style and FX disclosure.");
  command("ObjectManagerToggleFold", "Toggle Fold Selected", "Hierarchy", HotkeyScope::object_manager, "\\",
          "Unfold selected branches if any are folded; otherwise fold them all. Nested fold states are preserved.");
  command("ObjectManagerParentToNull", "Group under Null", "Hierarchy", HotkeyScope::tools, "Alt+G",
          "Wrap selected objects in a new parent null, preserving the hierarchy insertion workflow.");
  command("ObjectManagerDuplicate", "Duplicate Selection", "Hierarchy", HotkeyScope::tools, "Ctrl+D",
          "Duplicate the selected objects.");
  command("view.isolate", "Isolate", "View", HotkeyScope::tools, "Shift+Q",
          "Toggle isolation of the selected objects in the canvas.");
  command("view.isolate_hierarchy", "Isolate Hierarchy", "View", HotkeyScope::tools, "Ctrl+Shift+Q",
          "Toggle isolation of selected objects and their descendants.");
  command("RenderSettings", "Render Settings", "Render", HotkeyScope::application, "F5",
          "Open render settings to configure artboards, output format and destination.");
  command("StartRender", "Start Rendering", "Render", HotkeyScope::application, "F6",
          "Render using the output settings, or start the waiting render queue.");
  command("AddToRenderQueue", "Add to Render Queue", "Render", HotkeyScope::application, "Ctrl+M",
          "Queue the configured output without starting an idle queue.");
  command("timelinePreviousKey", "Previous Keyframe", "Animation", HotkeyScope::application, "J",
          "Move the playhead to the previous key on selected tracks, or visible tracks when none are selected.");
  command("timelineNextKey", "Next Keyframe", "Animation", HotkeyScope::application, "K",
          "Move the playhead to the next key on selected tracks, or visible tracks when none are selected.");
  command("timelinePreviousFrame", "Previous Frame", "Animation", HotkeyScope::application, "PgUp",
          "Move the playhead back one frame.");
  command("timelineNextFrame", "Next Frame", "Animation", HotkeyScope::application, "PgDown",
          "Move the playhead forward one frame.");
  command("timelineBackTen", "Back Ten Frames", "Animation", HotkeyScope::application, "Shift+PgUp",
          "Move the playhead back ten frames.");
  command("timelineForwardTen", "Forward Ten Frames", "Animation", HotkeyScope::application, "Shift+PgDown",
          "Move the playhead forward ten frames.");
  command("timelineAutoKey", "Toggle Auto Key", "Animation", HotkeyScope::application, "Alt+Shift+K",
          "Toggle automatic keying of edited properties at the playhead.");
  command("timelineStart", "Playback Start", "Animation", HotkeyScope::timeline, "Home",
          "Move the playhead to the playback range start.");
  command("timelineEnd", "Playback End", "Animation", HotkeyScope::timeline, "End",
          "Move the playhead to the playback range end.");
  command("timelineRangeStart", "Set Playback Start", "Animation", HotkeyScope::timeline, "B",
          "Set the playback range start to the current frame.");
  command("timelineRangeEnd", "Set Playback End", "Animation", HotkeyScope::timeline, "N",
          "Set the playback range end to the current frame.");
  command("timelineAnimatedOnly", "Show Animated Objects", "Animation", HotkeyScope::timeline, "U",
          "Show animated objects in the selection scope.");
  command("timelineAllObjects", "Show All Objects", "Animation", HotkeyScope::timeline, "Shift+U",
          "Show all objects in the selection scope, including objects without tracks.");
  command("timelineEasyEase", "Easy Ease", "Animation", HotkeyScope::timeline, "F9",
          "Apply Cubic Ease In-Out to selected adjacent keys, or to the next key when one key is selected in a track.");
  command("timelineEaseIn", "Easy Ease In", "Animation", HotkeyScope::timeline, "Shift+F9",
          "Apply Cubic Ease In to selected adjacent keys, or to the next key when one key is selected in a track.");
  command("timelineEaseOut", "Easy Ease Out", "Animation", HotkeyScope::timeline, "Ctrl+Shift+F9",
          "Apply Cubic Ease Out to selected adjacent keys, or to the next key when one key is selected in a track.");
  command("timelineToggleCurves", "Toggle Curve Editor", "Animation", HotkeyScope::timeline, "Shift+F3",
          "Switch between the dopesheet and curve editor.");

  // Photoshop's adjustment keys add the FX from the Create > FX menu to the selection.
  command("AddHueSaturationLuminance", "Hue / Saturation / Luminance", "FX", HotkeyScope::application, "Ctrl+U",
          "Add a Hue / Saturation / Luminance FX to the selected object.");
  command("AddLevels", "Levels", "FX", HotkeyScope::application, "Ctrl+L",
          "Add a Levels FX to the selected object.");
  command("NodeGraphArrange", "Arrange", "Node Graph", HotkeyScope::node_graph, "L",
          "Lay out the selected nodes by data flow, or every node at this level when fewer than two are selected.");

  command("ReleaseSelection", "Release", "Hierarchy", HotkeyScope::tools, "Ctrl+Shift+G",
          "Release the selected hierarchy containers using the existing animation-preserving Release command.");

  load_presets();
}

}  // namespace vecto::ui::windows
