"""Python classes, properties and the document hierarchy of the Vecto SDK."""
import argparse

import vecto


def explore(session: vecto.Session) -> dict:
    """Create a rectangle, read it through its class, wrap it in a Cloner and edit both in one undo step."""
    doc = session.new_document()
    board = doc.active_artboard
    rect = board.create(vecto.Rectangle, width=160, height=90)

    # Python inheritance: Rectangle -> Primitive -> Shape -> Node.
    assert isinstance(rect, vecto.Primitive) and isinstance(rect, vecto.Node)
    chain = [cls.__name__ for cls in type(rect).__mro__]

    # Generated attributes, registry addresses and sampled reads name the same property.
    rect.width = 200
    assert rect.width == rect.props["primitive.width"] == rect.at(0).width == 200

    # Mode properties are Choice enums; the document hierarchy is separate from Python inheritance.
    cloner = rect.wrap(vecto.Cloner, distribution=vecto.Cloner.Distribution.RADIAL)
    assert cloner.distribution is vecto.Cloner.Distribution.RADIAL
    assert rect.parent == cloner and cloner.children == [rect]

    # Several nodes, one native edit, one undo step.
    star = board.create(vecto.Star)
    doc.nodes(cloner, star).set(opacity=0.5)
    assert cloner.opacity == star.opacity == 0.5
    doc.undo()
    assert cloner.opacity == star.opacity == 1.0
    return {"rectangle": rect.id, "cloner": cloner.id, "star": star.id, "mro": chain}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("launch_id", nargs="?", help="Optional launch ID; omit when only one Vecto is open")
    args = parser.parse_args()
    with vecto.connect(args.launch_id) as session:
        print(explore(session))


if __name__ == "__main__":
    main()
