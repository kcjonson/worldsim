# Public documentation

Reference for people who make content for World-sim: modders and content authors writing XML definitions and Lua generators. It covers what the game reads from data files and nothing about how the engine is built.

## How this differs from the other docs

- `docs/design` is game design: what the game should do and why.
- `docs/technical` is engine internals for developers: architecture, systems, coding standards.
- `docs/public` is the data contract: which files the game loads, which elements and attributes it reads, and what it reports when they are wrong.

## Only what the loader reads

A reference page lists only what the loader reads. Planned features, ideas, and anything the parser ignores stay out. If an element is not on a page, the game does not read it.

The element and attribute tables are meant to be generated from a schema each loader declares in code, with hand-written descriptions merged in, and a build check keeps the pages matching the parser. Until that exists, tables are filled by hand from the parser, and a cell that cannot be confirmed from code reads `-`.

## Page shape

Every reference page has these sections, in this order.

1. Summary: what the definition kind is.
2. Where the files live: folders on disk, file naming, and the root element.
3. Elements: one heading per element with a one-line description, then a table with the columns Attribute, Type, Unit, Default, Values, Required, Description. Child elements get their own headings.
4. Examples: short and real, copied from files that ship with the game.
5. Validation errors: what the loader reports for a bad file, with the message and the cause.

Units are SI (metres, kilograms, seconds) unless a cell says otherwise. Mass is called mass.

## Index

- [Data reference](data/README.md): one page per definition kind.
