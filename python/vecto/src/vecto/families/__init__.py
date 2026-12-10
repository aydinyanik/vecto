"""Hand-written family classes (docs/plans/vecto-python-sdk.md class tree).

Generated leaf classes such as ``Rectangle`` or ``Cloner`` derive from the family the native catalog names (or from
the hand-written type class of their token, e.g. ``Layer3D``); family classes carry the family behaviour over
``vecto.rpc``. SDK-2a: shapes, paths, text, appearance/Styles/FX, generators, deformers, Fields/Effectors,
Instances. SDK-2b: media (Image, Video, Audio, GltfScene, GaussianSplat, AlembicReference, Scan, PaintLayer, DrawingLayer), Masks,
physics forces and joints, particles, Bones, Motion Trackers and 3D Layers; tags are ``vecto.tags``. API-043: Live
Dimensions.
"""
from ..node import Node
from ..tags import Tag
from .deformer import Deformer
from .dimension import Dimension, ExtraCreation
from .field import Effector, Field, FieldLayer, FieldOwner, RemapPoint
from .generator import EffectorEntry, Generated, Generator, Group, LayoutVariant, LiveBoolean, Modifier
from .instance import Instance
from .material_object import MaterialObject
from .media import (AlembicReference, Audio, DrawingLayer, GaussianSplat, GltfScene, Image, Mask, Media, MediaCreation, PaintLayer,
                    Scan, Video)
from .path import Anchor, Contour, CurvePoints, Path, PointTag
from .physics import Particles, Physics, PhysicsCreation, PhysicsForce, PhysicsJoint
from .rigging import Bone, Layer3D, MotionTracker, Rig, RigCreation, SceneCreation, SurfaceTrack, TrackPoint
from .shape import (Appearance, AppearanceEntry, FocusBlur, Effect, FxBaker, FxGraph, LensFlare, Lenia, ReactionDiffusion,
                    LensFlareElement, LensFlareGroup, Paint, Primitive, Shape, Styled, Styles, StyleTag)
from .spline_3d import Anchor3D, Contour3D, Spline3D
from .text import Text
from .tracking_solve import CameraSolve, Landmark, SolvedCamera

# Native family token -> class; an unknown token falls back to Node.
FAMILIES = {cls.family: cls for cls in (Primitive, Path, Spline3D, Text, Group, Instance, LiveBoolean, Generator,
                                        Modifier, Deformer, Field, Effector, Media, Mask, Physics, Particles, Rig,
                                        MotionTracker)}
FAMILIES["object"] = Node

# Native type token -> hand-written class carrying that type's behaviour (generated leaves of the token derive
# from it; nodes outside the catalog use it directly).
TYPES = {cls.type_token: cls for cls in (Image, Video, Audio, GltfScene, GaussianSplat, AlembicReference, Scan, PaintLayer,
                                         DrawingLayer, Mask, PhysicsForce, PhysicsJoint, Bone, MotionTracker, Layer3D,
                                         Dimension, MaterialObject)}

__all__ = ["AlembicReference", "Anchor", "Anchor3D", "Appearance", "AppearanceEntry", "Audio", "Bone", "CameraSolve",
           "Contour", "Contour3D", "CurvePoints", "Spline3D",
           "Deformer", "FocusBlur", "Lenia", "ReactionDiffusion",
           "Dimension", "DrawingLayer", "ExtraCreation", "Effect", "Effector", "EffectorEntry", "FAMILIES", "Field",
           "FieldLayer", "FieldOwner",
           "FxBaker", "FxGraph", "Landmark", "LensFlare", "LensFlareElement", "LensFlareGroup",
           "Generated", "Generator", "GaussianSplat", "GltfScene", "Group", "Image", "Instance", "Layer3D", "LayoutVariant",
           "LiveBoolean", "Mask", "MaterialObject", "Media", "MediaCreation", "Modifier", "MotionTracker", "Paint", "PaintLayer",
           "Particles", "Path", "Physics", "PhysicsCreation", "PhysicsForce", "PhysicsJoint", "PointTag", "Primitive",
           "RemapPoint", "Rig", "RigCreation", "Scan", "SceneCreation", "Shape", "SolvedCamera", "StyleTag", "Styled", "Styles", "SurfaceTrack", "TYPES",
           "Tag", "Text", "TrackPoint", "Video"]
