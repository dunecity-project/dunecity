# Translating DuneCity

Each language is a single file in `data/locale/<English name>.<code>.po` (for example `Russian.ru.po` or `French.fr.po`). The game discovers every `.po` file there at startup, lists it in the main-menu **Language** picker and in **Settings -> General -> Language**, and reads all language metadata from its PO header — no C++ changes are needed to add a new language.

## Starting a new language

Requires GNU gettext (`xgettext`, `msgmerge`, `msgattrib`).

```sh
python3 scripts/update-locale.py --new Polish pl Polski
```

This refreshes `data/locale/dunelegacy.pot` and creates `data/locale/Polish.pl.po` populated with every translatable string from the source code (`_()` / `N_()`), original Dune II texts, campaign briefings and region lines, achievements, mod descriptions, house names and computer player names.

To refresh an existing language file after code or data changes and verify printf placeholders:

```sh
python3 scripts/update-locale.py Russian
```

Running `python3 scripts/update-locale.py` with no arguments refreshes the template and reports coverage and placeholder mismatches for every language.

## Header fields

All optional fields live in the PO header entry (`msgid ""`):

| Header | Purpose |
| --- | --- |
| `X-Native-Name` | Name shown in the language picker and Settings (e.g. `Русский`, `Français`). Falls back to the filename prefix. |
| `X-Dune2-Files` | Extension of original Dune II text/art files to load (`ENG`, `FRE`, `GER`). Defaults to `ENG`, in which case original Dune II texts are translated through the `.po` file. |
| `X-Dune2-PAK-Files` | Comma-separated Dune II `.PAK` archives required by this language. Defaults to `ENGLISH.PAK,HARK.PAK,ATRE.PAK,ORDOS.PAK`. |
| `X-Dune2-Voices` | Original Dune II voice prefix (e.g. `F`, `G`) when the PAK contains native voices. |
| `X-Dune2-Map-Caption` | Y-offset row in `MAPMACH.CPS` for the localized map caption (`96` for French, `120` for German). |
| `X-Intro-Voices` | Set to `yes` if the intro narration audio matches this language. |
| `X-Recorded-Voices` | Name of a `[Voices <Name>]` set in `mods/Razor/data/SOUNDS.INI` (e.g. `Russian`). Selecting the language switches recorded voices to this set automatically; players can still override it under **Settings -> Audio**. |
| `X-Font` | Optional TTF font filename in `data/` or a `.PAK` archive for scripts not covered by the bundled `Philosopher-Bold.ttf` (which already covers Latin and Cyrillic). |
| `X-House-Forms-<House>` | Comma-separated inflected forms of a house name (`Harkonnen`, `Atreides`, `Ordos`, `Fremen`, `Sardaukar`, `Mercenary`, `Neutral`, `Rebels`, `Emperor`) in consistent case order, used when substituting house names in shared campaign briefings. |
| `X-House-Head-Forms` | Comma-separated patterns for `"the head of %s"` matching the case order of `X-House-Forms-Emperor` (`%s` receives the second/genitive form of the replacing house). |

## Translation notes

- Keep `%s`, `%d`, `%.1f`, `%%` placeholders in the exact same order and count.
- Preserve leading/trailing spaces and `\n` / `\r` line breaks used in narrow UI boxes.
- Keep sidebar and button captions concise so they fit within the HUD and two-column in-game menus.
