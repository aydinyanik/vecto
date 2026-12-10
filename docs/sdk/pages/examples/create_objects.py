"""Create a shape, group it, clone it and drive the clones with an Effector and a Field."""
import argparse

import vecto


def build(session: vecto.Session) -> dict:
    """Each creation (with its values) is one undo step; wrapping and child creation use explicit nodes."""
    doc = session.new_document()
    board = doc.active_artboard
    orange = vecto.Color.srgb(1.0, 0.4, 0.1)
    rect = board.create(vecto.Rectangle, {"appearance.base.fill.color": orange},
                        width=40, height=40, position=(200, 180))
    group = rect.wrap(vecto.Null)  # The rectangle becomes the Null's child.
    group.name = "Tile"
    cloner = group.wrap(vecto.Cloner, distribution=vecto.Cloner.Distribution.GRID)
    effector = cloner.create_child(vecto.RandomEffector)  # Added to the Cloner's Effector list.
    field = effector.create_child(vecto.LinearField)  # Added to the Effector's Field layers.
    title = board.create_text("Hello", position=(40, 40))
    print("Effectors:", [entry.effector_node.name for entry in cloner.effectors])
    print("Field used by:", [node.name for node in field.used_by])
    return {"rectangle": rect, "group": group, "cloner": cloner, "effector": effector, "field": field, "text": title}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("launch_id", nargs="?", help="Optional launch ID; omit when only one Vecto is open")
    args = parser.parse_args()
    with vecto.connect(args.launch_id) as session:
        print(build(session))


if __name__ == "__main__":
    main()
