# Figma Primitives snapshot

An offline copy of the Figma file "Figma Primitives"
(`a2Q6nPHU1XaIfiI4eJ259D`), so that the Figma importer and the exporters
can be tested without a Figma token or network access.

The file is authored for qtpsd and holds one case per top-level node:
25 pages, 272 cases (269 frames and 3 sections: two on page 17 and
"Round Display" on page 25).

| File | Content |
|---|---|
| `file.json` | Response of `GET /v1/files/:key?geometry=paths`, version `2436204003707282859`, last modified 2026-12-23T15:35:17Z. The keys `thumbnailUrl` (a signed, expiring URL) and `role` were removed; nothing else was changed. |
| `index.json` | One entry per case: `page` (1-based), `pageName`, `id`, `name`, `type`, `file`. |
| `renders/*.png` | Figma's own rendering of each case (`GET /v1/images/:key?ids=...&format=png&scale=1`). This is the reference image. |
| `images/<imageRef>` | The source of every image fill (`GET /v1/files/:key/images`), named by its `imageRef`. PNG data without a file extension. |

Pages 1-14 are the original 137 cases. Pages 15-25 (added 2026-12-23)
cover arcs and vectors, transforms, frames and sections, image fills,
advanced strokes, text, auto layout, constraints, components, masks,
visibility and variables, and four composite screens.

## Updating

With a Figma personal access token that can read the file:

1. Fetch `GET /v1/files/a2Q6nPHU1XaIfiI4eJ259D?geometry=paths` and store
   it as `file.json` without `thumbnailUrl` and `role`.
2. For every child of every page, request
   `GET /v1/images/a2Q6nPHU1XaIfiI4eJ259D?ids=<ids>&format=png&scale=1`
   (about 40 ids per request) and store the images in `renders/` as
   `<page, two digits>-<name>-<id with ":" as "_">.png`.
3. Fetch `GET /v1/files/a2Q6nPHU1XaIfiI4eJ259D/images` and store each
   image in `images/` under its `imageRef`.
4. Regenerate `index.json` and update the version and date above.

Existing pages keep their order: tests address pages by index. Add new
cases on new pages at the end.
