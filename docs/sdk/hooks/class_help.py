"""Editorial help and navigation order for SDK classes (keys are full class paths).

Method and attribute prose comes from SDK docstrings; this file only adds class-level explanations where a class
docstring is too terse, examples for the main entry points, and the class-reference sections.
"""

LAUNCH = 'with vecto.connect() as session:'

# Class-reference sections in navigation order; listed classes keep this order. Unlisted classes are placed by
# reference.py's rules (vecto.rpc modules, Node subclasses -> Families, Tag subclasses -> Tags, else Values).
SECTIONS = {
    "Session, Document and Artboard": [
        "vecto.session.Session", "vecto.document.Document", "vecto.document.Artboard", "vecto.nodeset.Selection",
        "vecto.timeline.Timeline", "vecto.library.Swatches", "vecto.library.Libraries",
        "vecto.color_management.ColorManagement", "vecto.catalog.Catalog",
        "vecto.rpc.discovery.Instance"],
    "Node": [
        "vecto.records.Entity", "vecto.node.Node", "vecto.nodeset.NodeSet", "vecto.node.Props", "vecto.node.Transform",
        "vecto.node.WorldTransform", "vecto.node.Sampled", "vecto.node.PropertyAttribute"],
    "Families": [
        "vecto.families.shape.Shape", "vecto.families.shape.Primitive", "vecto.families.path.Path",
        "vecto.families.text.Text", "vecto.families.generator.Group", "vecto.families.rigging.Layer3D",
        "vecto.families.instance.Instance", "vecto.families.generator.LiveBoolean",
        "vecto.families.generator.Generator", "vecto.families.generator.Modifier", "vecto.families.deformer.Deformer",
        "vecto.families.field.Field", "vecto.families.field.Effector", "vecto.families.media.Media",
        "vecto.families.media.Image", "vecto.families.media.Video", "vecto.families.media.Audio",
        "vecto.families.media.GltfScene", "vecto.families.media.AlembicReference", "vecto.families.media.Scan",
        "vecto.families.media.PaintLayer",
        "vecto.families.media.DrawingLayer", "vecto.families.media.Mask", "vecto.families.physics.Physics",
        "vecto.families.physics.PhysicsForce", "vecto.families.physics.PhysicsJoint",
        "vecto.families.physics.Particles", "vecto.families.rigging.Rig", "vecto.families.rigging.Bone",
        "vecto.families.rigging.MotionTracker"],
    "Catalog classes": [],  # generated leaf classes from the catalog snapshot
    "Tags": [
        "vecto.tags.Tag", "vecto.tags.ConstraintTag", "vecto.tags.IKChain", "vecto.tags.PosesTag", "vecto.tags.TrackTag",
        "vecto.tags.LandmarkTag",
        "vecto.tags.RigidBody", "vecto.tags.SoftBody", "vecto.tags.Rope", "vecto.tags.Fluid", "vecto.tags.Granular",
        "vecto.tags.AudioFX", "vecto.graph.Graph"],
    "Values, records, errors and jobs": [
        "vecto.values.Color", "vecto.values.Vec2", "vecto.values.Choice", "vecto.rpc.client.VectoError",
        "vecto.errors.Refused", "vecto.errors.StaleState", "vecto.rpc.client.OutcomeUnknown", "vecto.jobs.Job",
        "vecto.records.Record"],
    "vecto.rpc (low level)": [
        "vecto.rpc.client.Connection", "vecto.rpc.client.Document", "vecto.rpc.client.Documents",
        "vecto.rpc.client.Jobs", "vecto.rpc.client.Operations", "vecto.rpc.client.Preview"],
}
# Mixins that give families/artboards/nodes their behaviour: listed under "Shared bases" in their section.
SHARED_BASES = {
    "Session, Document and Artboard": ["vecto.delivery.ArtboardDelivery", "vecto.families.media.MediaCreation",
                                       "vecto.families.physics.PhysicsCreation", "vecto.families.rigging.SceneCreation",
                                       "vecto.families.rigging.RigCreation"],
    "Node": ["vecto.tags.TagOwner", "vecto.nodeset_ops.SceneOps"],
    "Families": ["vecto.families.shape.Appearance", "vecto.families.shape.Styles", "vecto.families.shape.Styled",
                 "vecto.families.field.FieldOwner", "vecto.families.field._Remapped",
                 "vecto.families.generator.Generated", "vecto.families.tracking_solve.CameraSolveMethods"],
}
SECTION_HELP = {
    "Session, Document and Artboard": "Attach to one desktop with `vecto.connect`, then work through its active "
        "Document and Artboards.",
    "Node": "Node is the base of every hierarchy object: name, hierarchy, transform, properties, keys and edits. "
        "NodeSet edits several nodes in one undo step.",
    "Families": "Hand-written family classes carry each object family's behaviour. `doc.node(id)` returns the most "
        "specific class: a catalog class, else its family class, else Node.",
    "Catalog classes": "Generated from the desktop's native type catalog: one class per creatable type with typed "
        "attributes and Choice enums. A running session generates them at connect time; this reference and the "
        "IDE stubs use the checked-in snapshot of the same catalog.",
    "Tags": "Components on an owner node (constraints, physics bodies, node graphs, Audio FX). `node.tags` lists them.",
    "Values, records, errors and jobs": "Typed values, read-only records describing sub-objects, exceptions and "
        "background jobs.",
    "vecto.rpc (low level)": "The flat protocol binding the SDK and vecto-mcp use: string IDs in, native JSON "
        "receipts out. Prefer the object model above for scripts.",
}

SUMMARIES = {
    "vecto.session.Session": "One attached Vecto desktop: the active document, project tabs and the state guard.",
    "vecto.document.Document": "The active document: artboards, nodes by ID, selection, timeline, undo and render.",
    "vecto.document.Artboard": "One artboard: size, root children and creation onto it.",
    "vecto.node.Node": "A hierarchy object with its properties, keys, hierarchy edits and sampled reads.",
    "vecto.nodeset.NodeSet": "Several nodes edited as one native multi-target command (one undo step).",
    "vecto.catalog.Catalog": "The desktop's native type catalog and the leaf classes generated from it.",
    "vecto.rpc.discovery.Instance": "A running desktop advertised for automation (public as vecto.Launch).",
    "vecto.rpc.client.Connection": "Low-level connection to one explicitly selected Vecto desktop instance.",
    "vecto.rpc.client.Document": "Low-level task namespaces (create, properties, timeline, …) over object IDs.",
    "vecto.rpc.client.Preview": "Rendered PNG bytes and the metadata returned with a preview.",
    "vecto.rpc.client.VectoError": "A native automation error with its machine-readable code and response.",
    "vecto.rpc.client.OutcomeUnknown": "A mutation whose reply was lost: recover it before retrying.",
    "vecto.rpc.client.Operations": "Inspect or request cancellation of an operation by its operation ID.",
    "vecto.rpc.client.Jobs": "Inspect, cancel and retrieve asynchronous preview jobs (low level).",
    "vecto.rpc.effects._Commands": "Shared native command handling of Effects and Styles.",
    "vecto.rpc.constraints._Edits": "Shared guarded native edits of Constraints, Rigs and PointTags.",
}

HELP = {
    "vecto.session.Session": "Create it with `vecto.connect()` (one running desktop) or `vecto.connect(launch)` and use it as a context manager. "
        "`session.document` is the active Document. The session passes the document state it last saw to every "
        "mutation: a desktop change in between raises StaleState and nothing is applied; `session.refresh()` "
        "adopts the current state. `session.rpc` is the underlying low-level Connection.",
    "vecto.document.Document": "Obtain it from `session.document` (or `session.new_document()`). It follows the "
        "desktop's active project tab. `doc.node(id)` and `doc.find(...)` return nodes as their most specific class; "
        "`doc.nodes(a, b)` is a NodeSet for one multi-target edit.",
    "vecto.document.Artboard": "Obtain it from `doc.active_artboard` or `doc.artboards`. `create` makes a node "
        "with the desktop's creation command and sets its values in the same undo step; the artboard must be the "
        "active one, as for desktop creation.",
    "vecto.node.Node": "Every hierarchy object is a Node. Generated attributes (`rect.width`) and `node.props[...]` "
        "read the authored base value; `node.at(frame)` reads sampled values. Setting a value follows the "
        "Inspector's keying rule. Hierarchy (Object Manager) parenting is separate from this Python inheritance.",
    "vecto.catalog.Catalog": "`session.catalog` holds the attached desktop's catalog: `types`, `properties` and "
        "`classes` (type token -> generated class). The generated classes of the latest session are also "
        "reachable as `vecto.<Name>`.",
    "vecto.rpc.discovery.Instance": "`vecto.instances()` lists advertised desktops. Pass one (or its `id`) to "
        "`vecto.connect`. The credential is used by the connection protocol; keep it out of shared logs.",
    "vecto.rpc.client.Connection": "Use `vecto.rpc.connect(instance_id)` only when you need the flat protocol "
        "binding; `session.rpc` is the same object for an SDK session.",
    "vecto.rpc.client.OutcomeUnknown": "A missing reply does not prove a mutation failed. Keep the operation ID "
        "and inspect it with `session.operation(id)` before retrying.",
    "vecto.rpc.effects._Commands": "Internal implementation base; use Effects or Styles through the rpc Document.",
    "vecto.rpc.constraints._Edits": "Internal implementation base; use Constraints, Rigs or PointTags through the "
        "rpc Document.",
}

EXAMPLES = {
    "vecto.session.Session": f"import vecto\n\n{LAUNCH}\n    print(session.projects)\n    doc = session.document",
    "vecto.document.Document": f"import vecto\n\n{LAUNCH}\n    doc = session.document\n"
        "    for node in doc.find(type=vecto.Shape):\n        print(node.name, node.type)",
    "vecto.document.Artboard": f"import vecto\n\n{LAUNCH}\n    board = session.document.active_artboard\n"
        "    rect = board.create(vecto.Rectangle, width=120, height=80)\n    print(board.name, board.children)",
    "vecto.node.Node": f"import vecto\n\n{LAUNCH}\n    board = session.document.active_artboard\n"
        "    rect = board.create(vecto.Rectangle, width=120, height=80)\n    rect.set(opacity=0.5)\n"
        '    rect.key("position.x", frame=0, value=10)\n    print(rect.parent, rect.at(0).position_x)',
    "vecto.nodeset.NodeSet": f"import vecto\n\n{LAUNCH}\n    doc = session.document\n"
        "    board = doc.active_artboard\n    a = board.create(vecto.Rectangle)\n    b = board.create(vecto.Star)\n"
        "    doc.nodes(a, b).set(opacity=0.8)  # one undo step",
    "vecto.catalog.Catalog": f"import vecto\n\n{LAUNCH}\n    cloner = session.catalog.classes[\"cloner\"]\n"
        "    print(cloner is vecto.Cloner, list(cloner.Distribution))",
    "vecto.rpc.discovery.Instance": "import vecto\n\nfor launch in vecto.instances():\n    print(launch.id, launch.pid)",
    "vecto.jobs.Job": f"import vecto\n\n{LAUNCH}\n    doc = session.document\n"
        "    preview = doc.render(10, max_size=256).wait()\n    open(\"frame.png\", \"wb\").write(preview.png)",
    "vecto.rpc.client.VectoError": f"import vecto\n\ntry:\n    {LAUNCH}\n        session.document.undo()\n"
        "except vecto.VectoError as error:\n    print(error.code)",
    "vecto.errors.Refused": f"import vecto\n\n{LAUNCH}\n    board = session.document.active_artboard\n    try:\n"
        '        board.create(vecto.Rectangle, {"cloner.distribution": "radial"})\n'
        "    except vecto.Refused as refusal:\n        print(refusal.code, refusal.refused_targets)",
    "vecto.errors.StaleState": f"import vecto\n\n{LAUNCH}\n    try:\n        session.document.undo()\n"
        "    except vecto.StaleState:\n        session.refresh()  # adopt the desktop's current state, then retry",
    "vecto.rpc.client.OutcomeUnknown": "# error is a caught vecto.OutcomeUnknown; session is attached to the same "
        "desktop.\nprint(session.operation(error.operation_id))",
    "vecto.rpc.client.Connection": 'import vecto\n\nwith vecto.rpc.connect("your-launch-id") as connection:\n'
        "    print(connection.document.context())",
    "vecto.rpc.client.Document": 'import vecto\n\nwith vecto.rpc.connect("your-launch-id") as connection:\n'
        "    document = connection.document\n    print(document.query_all())",
    "vecto.rpc.client.Preview": "# job_id is returned by connection.document.preview(...).\n"
        "preview = connection.jobs.result(job_id)\nopen(\"preview.png\", \"wb\").write(preview.png)",
    "vecto.rpc.client.Jobs": "# job_id is returned by connection.document.preview(...).\n"
        "print(connection.jobs.get(job_id))",
    "vecto.rpc.client.Operations": "# operation_id is the ID of an already submitted operation.\n"
        "print(connection.operations.get(operation_id))",
    "vecto.rpc.effects._Commands": "# Use a concrete namespace of an rpc Connection.\n"
        "effects = connection.document.effects\nstyles = connection.document.styles",
    "vecto.rpc.constraints._Edits": "# Use a concrete namespace of an rpc Connection.\n"
        "constraints = connection.document.constraints\nrigs = connection.document.rigs",
}

ATTRIBUTE_HELP = {
    "connection": "Connection used to send this namespace's native requests.",
    "instance": "Instance selected for this connection.",
    "admission_window": "Latest native admission window returned by the protocol.",
    "capabilities": "Capabilities advertised by the desktop during the initial handshake.",
    "endpoint": "Native transport endpoint advertised by this Instance.",
    "pid": "Operating-system process ID of the advertised desktop.",
    "protocol": "Advertised native automation protocol version.",
    "credential": "Private connection credential; omit it from shared output.",
    "png": "PNG image bytes of a finished preview.",
    "metadata": "Native result metadata accompanying the preview image.",
    "code": "Machine-readable native error code.",
    "response": "Native error response, when available.",
    "operation_id": "Operation ID to inspect before retrying.",
    "method": "Native method submitted by the uncertain operation.",
    "params": "Parameters submitted by the uncertain operation.",
    "cause": "Underlying exception that prevented confirmation of the outcome.",
}
