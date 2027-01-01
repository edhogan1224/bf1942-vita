# Menus (MemeFile 2.0)

Status: **container decoded and verified (all 94 menu files of the three mods parse: 63,761 objects of 97 classes); field layouts known for `TransformNode` and the basic data classes only.** Reader: `tools/meme.py`. Source: the Mac client decompilation (`dice::meme::ClassIStream::streamStart`, `Object::load`, `IStream::stream*`, the classes' `onStream`), checked against the files.

Menu files sit in `menu.rfa` as `menu/<name>` with no extension (`menu/InGame`, `menu/RadioMenu`, `menu/MainMenu`, …). Each holds one tree of `dice::meme` objects: nodes (layout, pictures, text, buttons), effects (colour, alpha), actions and data (variables the game sets, such as `Radio/RadioGameMode`).

## Container

All numbers are little-endian.

| Part | Contents |
|---|---|
| version | a short string (u8 length, bytes): `MemeFile 2.0` |
| string table | short strings until an empty one; entry 1 is the first. Holds class names (`dice::meme::TransformNode`) and object names (`Radio/RadioAlpha`) |
| root | u16 class index, then the root object's payload, without a record header (`Object::loadNew`) |

In the body, an object's name and class are u16 indices into the string table, 0 for none.

## Object record

| Offset | Type | Meaning |
|---|---|---|
| 0 | u32 | size of the record, counted from this field |
| 4 | u16 | object name (0: anonymous) |
| 6 | u16 | class name |
| 8 | … | the class's `onStream` fields, base class first |

- **Named objects:** a named object is shared. A later record with only its name refers back to it, and a name with no class loads `menu/<name>` as a separate file (`Object::loadNewStream`; for example `SplashScreenLayer`).
- **Null records:** a record with neither name nor class (size 8) is a null pointer, such as a node without a next node.
- **Sizes:** the loader checks each record's size after reading it, so a reader can skip classes it does not know.
- **Class 0:** every class-0 record in the files has size 8. There are 577 references by name.

Primitives (`IStream`): ubyte 1 byte, ushort 2, ulong / slong / int 4, float 4, bool 1. A string (`streamString`) is a u32 length and its bytes. Pictures, fonts and sounds are a u8 length and a path, for example `Menu/menu_addserver_512x128.tga`.

## Layouts read

| Class | Fields after the record header |
|---|---|
| `Node` (base of every node) | next node (object) |
| `TransformNode` | next node; X, Y; Width, Height (4 floats, `Coordinate2`); transformed node (object). All 4,769 in the files have this layout |
| `PictureNode` | next node; picture |
| `StringData` | string |
| `FloatData`, `IntData`, `BoolData` | value |

Other classes are read as a record holding child records and bytes of their own.

**How children are found:** the reader scans the payload for records whose class index names a `dice::meme::` class, or that are size-8 class-0 records. This is a heuristic. Floats can look like a record: within a `TransformNode` the numbers 0, 122, 256 and 128 once did. Classes with a known layout (`TransformNode`) are therefore read field by field, and leaves (the data classes) are not scanned.

## Coordinates

Positions are in an 800 × 600 screen and nest: a `TransformNode` places its transformed node relative to its own position.

The soldier's health icon (`Soldier/SoldierHealthBarIcon` in `menu/InGame`) sits under a `TransformNode` at (90, 525), 64 × 64, and an inner one at (−43, 0). That gives (47, 525), which matches the (47.5, 525) measured on captures of the original ([hud.md](hud.md)).

## Custom Game page

Read from the Mac client: the list shows each folder of `Mods/` with an `init.con`: icon (not drawn here), name (`game.CustomGameName`, looked up in the lexicon), version (`game.setCustomGameVersion`, XPack2: `game.customGameVersion`). The running one has the colour 0.68 / 0.71 / 0.52 and is selected, the others 0.8 grey. Below it the description (`customGameInfo`, a lexicon key) and the web address. `ActivateCustomGame` restarts the program with that game; `VisitWebPage` does nothing here.

## Wounds and hits in `menu/InGame`

- `KillMessage/KillMessage` (text) with `KillMessage/ShowKillMessage`: the local kill message, the line of the player's own death
  (`BfMenu::outputLocalKillMessage`, from `GameServer::handleScore`), up until the player is in again (`BfMenu::updateHud` clears it).
  The lines: a kill is killer + the lexicon's text for the template it was made with (`K98`: "K 98"; none: `DEFAULT_KILL_TEXT`,
  "killed") + victim, with two literals between the parts that the decompilation does not show (taken as " [" and "] "); a team
  kill is killer + `TEAM_KILL`; a death with no killer is victim + `DEATH` ("is no more").
- `HitFromDir/HitFromDir` 1 to 8: the side a wound came from, 1 ahead, clockwise (sectors of 45°; Mac client `GameServer::giveDamage`), 0 none; the file clears it after 0.2 s. `HitFromDir/HitFromDirAlpha`: damage over full hit points, at most 0.75. Any side tints the screen red; 2 to 8 also show `ingame_hit_indicator_64x128`.
- `CrossHair/HitIndicationTime`: opacity of four slanted marks round the crosshair when a shot struck. How long they last is guessed (0.5 s).

## Open

- The classes `engine/menu.cpp` reads are in its class table, one letter per field (`O` object, `s` path, `S` / `W` text, `f` float, `i` int,
  `b` bool). `BfVariablePictureFillNode` is null, empty picture, full picture, value, most, int length, two bytes (first 1: fills to the right; the upright ones are read, not drawn). `BfLocaleData` holds one `BoolData` named `Locale/Valid` and is passed over; `BfEditData` has no fields (an edit field's words). Eight more, all in `ingame` only, are not read: `VariableEffectNode`, `AlphaFadeEffect`, `BfScrollPictureNode`, `BfOccupiedVehicleNode`, `BfOccupiedVehicleData`, `BfVariablePictureFillNode2`, `ActionFunction`, `RotateAroundCoordinateEffect`. `RotateEffect` turns a picture about its middle, radians anticlockwise.
- What some numbers in `BfNewListBoxNode` and `BfAddSubEffectNode` mean: guessed.
- How the game binds data names (`Radio/RadioAlpha`, `Weapon/CurrentWeaponTimeOut`) to its state.
- The `Width` / `Height` meaning when a node is not a picture.
