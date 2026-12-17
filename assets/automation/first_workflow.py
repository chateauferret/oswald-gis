"""Requirement 27.4 example: select, brush, filter, and clear selection."""

import oswald


with oswald.connect() as session:
    terrain = session.layers.find("Elevation")

    session.selection.by_value(
        layer=terrain,
        minimum_ft=-500,
        maximum_ft=500,
        feather_percent=25,
    )

    brush = session.brushes.describe("elevation")
    if brush.id != "elevation":
        raise RuntimeError("Stable Elevation brush ID mismatch")
    session.brushes.fill(
        layer=terrain,
        brush=brush.id,
        parameters={"Operation": "Minimum", "Elevation": 250},
    )

    fill = session.filters.describe("fill")
    if "maximum" not in fill.operations:
        raise RuntimeError("Fill filter does not advertise Maximum")
    session.filters.apply(
        layer=terrain,
        id=fill.id,
        operation="maximum",
        value_ft=32767,
    )

    session.selection.clear()
