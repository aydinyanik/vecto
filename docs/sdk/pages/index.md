# Make artwork with Python

Use Python to create shapes, arrange a hierarchy, edit properties, add animation,
and render results in the running Vecto desktop. The `vecto` SDK gives you Python
objects for the document: a `Session` attached to one desktop, its `Document` and
`Artboard`s, and a `Node` for every object, typed by its class (`vecto.Rectangle`,
`vecto.Cloner`, `vecto.LinearField`, …).

## Start with something visible

[**Create and animate a blue rectangle →**](first-script.md)

Open a new project, create an editable rectangle, animate it between two positions,
and save a PNG of the halfway frame. The tutorial includes a complete runnable
script and explains each step.

## Learn how the SDK is organized

[**Objects, classes and the document hierarchy →**](object-model.md)

A rectangle in your document is a `vecto.Rectangle` object whose attributes are its
Inspector properties. Learn how Python inheritance (Rectangle → Primitive → Shape →
Node) differs from the document hierarchy (a Cloner containing the rectangle).

## Find what you want to create

[**What can I create? →**](objects/index.md)

Shapes, groups, generators, deformers, Fields, Effectors, text, media and other
objects, with the Python call that creates each.

## Look up a class

[**Class reference →**](reference/index.md)

The reference follows the class tree: Session, Document and Artboard; Node and its
families; one generated class per creatable object type with its typed properties
and choices; tags; values, errors and jobs; and the low-level `vecto.rpc` binding.
Every class page shows its inheritance and links inherited members to the class
that defines them.

Install the client into your Python environment from the repository root with
`python -m pip install ./python/vecto`. It includes type stubs, so editors complete
generated classes such as `vecto.Rectangle` before you connect.
