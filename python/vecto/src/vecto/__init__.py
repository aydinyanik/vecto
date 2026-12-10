"""Vecto Python SDK: an object model over the native automation bridge.

``vecto.connect(instance)`` returns a ``Session`` whose ``document`` holds artboards and typed nodes; leaf classes
(``vecto.Rectangle``, ``vecto.Cloner``, …) are generated from the attached desktop's catalog. The flat protocol
binding lives in ``vecto.rpc``. Importing this package never imports Qt or MCP.
"""
from . import rpc
from .catalog import REGISTRY as _REGISTRY
from .color_management import ColorManagement
from .delivery import Marker
from .document import Artboard, Document, Shot
from .errors import OutcomeUnknown, Refused, StaleState, VectoError
from .families import (AlembicReference, Anchor, Anchor3D, AppearanceEntry, Audio, Bone, Contour, Contour3D, Deformer,
                       FocusBlur, Dimension, DrawingLayer,
                       Effect, Effector, EffectorEntry, Field, FieldLayer, FxBaker, FxGraph, GaussianSplat, Generator, GltfScene, Group, Image,
                       Instance, LensFlare, LensFlareElement, LensFlareGroup, Lenia, ReactionDiffusion,
                       Layer3D, LayoutVariant, LiveBoolean, Mask, MaterialObject, Media, Modifier, MotionTracker, Paint, PaintLayer,
                       Particles, Path, Physics, PhysicsForce, PhysicsJoint, PointTag, Primitive, RemapPoint, Rig, Scan,
                       Shape, Spline3D, StyleTag, SurfaceTrack, Text, TrackPoint, Video)
from .families.tracking_solve import CameraSolve, Landmark, SolvedCamera
from .graph import Graph, GraphListItem, GraphNode
from .jobs import Job
from .families.materials import Material, Materials
from .library import Asset, Libraries, Swatch, SwatchGroup, Swatches
from .node import Entity, Key, Node, Props, Record, Reference, Sampled, Track, Transform, WorldTransform
from .nodeset import NodeSet, Selection
from .rpc.discovery import Instance as Launch, instances
from .session import Session, connect
from .tags import (AudioEffect, AudioFX, AudioFieldLayer, AudioProbe, MaterialTag, ConstraintTag, Fluid, Granular, IKChain,
                   LandmarkTag, PosesTag, RigBinding, RigidBody, Rope, SoftBody, Tag, TrackTag)
from .timeline import Timeline
from .values import Choice, Color, Vec2


def __getattr__(name: str):
    """Generated leaf classes of the most recently connected session (``vecto.Rectangle``)."""
    try:
        return _REGISTRY[name]
    except KeyError:
        raise AttributeError(f"module 'vecto' has no attribute {name!r} (connect first for generated classes)") \
            from None


def __dir__():
    return sorted(set(globals()) | set(_REGISTRY))


__all__ = ["AlembicReference", "Anchor", "Anchor3D", "AppearanceEntry", "Artboard", "Asset", "Audio", "AudioEffect",
           "AudioFX", "Contour3D", "Spline3D",
           "Material", "MaterialObject", "Materials", "MaterialTag", "AudioFieldLayer", "AudioProbe", "Bone", "Choice", "Color", "ColorManagement", "ConstraintTag", "Contour",
           "Deformer", "FocusBlur", "Lenia", "ReactionDiffusion", "Dimension",
           "Document", "DrawingLayer", "Effect", "Effector", "EffectorEntry", "Entity", "Field", "FieldLayer",
           "Fluid", "FxBaker", "FxGraph", "LensFlare", "LensFlareElement", "LensFlareGroup", "GaussianSplat", "Generator", "GltfScene", "Granular", "Graph", "GraphListItem", "GraphNode", "Group",
           "CameraSolve", "IKChain", "Image", "Instance", "Job", "Key",
           "Landmark", "LandmarkTag", "Launch", "Layer3D", "LayoutVariant", "Libraries", "LiveBoolean", "Marker", "Mask", "Media", "Modifier",
           "MotionTracker", "Node", "NodeSet", "OutcomeUnknown", "Paint", "PaintLayer", "Particles", "Path", "Physics",
           "PhysicsForce", "PhysicsJoint", "PointTag", "PosesTag", "Primitive", "Props", "Record", "Reference", "Refused",
           "RemapPoint", "Rig", "RigBinding", "RigidBody", "Rope", "Sampled", "Scan", "Selection", "Session", "Shape", "Shot",
           "SoftBody", "SolvedCamera", "SurfaceTrack", "StaleState", "StyleTag", "Swatch", "SwatchGroup", "Swatches", "Tag", "Text", "Timeline",
           "Track", "TrackPoint", "TrackTag", "Transform", "Vec2", "VectoError", "Video", "WorldTransform", "connect",
           "instances", "rpc"]
