# Design

The person who uses this app has a game on the other screen, or behind the window. They look at the app for two seconds, click, and look back at the game. Everything below follows from that.

## One idea

A photo has four layers: **Shot**, **Characters**, **Performance**, **Light**. Each layer has one flat colour, everywhere: its block in the right column, its tabs, its selected tiles, its sliders. Colour says where you are. It is never decoration.

| | Colour | Use |
|---|---|---|
| Shot | `#7ba7f0` | lens, distance, angle, format |
| Characters | `#7cc08a` | who is in the scene |
| Performance | `#f0b93a` | pose, expression, marks, hands |
| Light | `#ee8fb0` | hour, weather, lamps, set, LUT |
| Photo | `#c3422d` | one button only |
| Neutral | `#17181c` to `#3a3f49`, ink `#eceef2` | all the rest |

A layer that is as the game left it has a dark tint of its colour. A chosen layer has the full colour. A locked layer is neutral with coloured text. The three states differ by more than the hue.

**Why a dark base.** The app stays open beside a game that is often dark. A white page beside it changes how the eye reads the exposure of the photo. The neutral has no strong hue for the same reason: it must not colour the judgment.

## Rules

- Flat areas. No gradient, shadow, glow, blur, border or rounded corner. A change of colour is the only edge.
- One typeface, Archivo, in few sizes. Bebas Neue for the word SHUTTERSIX only, as in the mod.
- One grid: 8 px steps, equal edges, the four blocks always at the same place.
- Targets of 44 px at least. Text contrast of 4.5 at least. Both are measured by `tests/ui.smoke.mjs`.
- No confirmation box. Undo and "Put back" instead.
- A success that one can see says nothing. A message comes only when something is missing or when there is something to do.
- Words of a photographer, not of a program. An error says what to do.

## Pictures

There is no stock picture and no icon for a pose. `ui/art.js` draws each card from the values of the preset: the same lens, the same distance and angle, the same lamps with their colours, the same hour, the colours of the LUT. If two cards look alike, their values are alike. It is also a check: a badly aimed camera shows on the card before anyone starts the game.

The drawing is not a promise of the final image. It shows the frame and the direction of the light, not the faces nor the clothes of the game.

## What the guides gave, and what was left out

- *ui-ux-pro-max*: target size, contrast, visible focus, reduced motion, empty states that teach, undo. Its palettes and styles with effects were not used.
- *taste-skill*: one system, equal edges, plain copy, no sign of a template. Its rules for marketing pages were not used: this is a tool.
