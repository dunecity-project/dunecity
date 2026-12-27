# DuneCity

DuneCity is a real-time strategy game based on Dune Legacy, the open-source remake of Dune II. Harvest spice, build a base and fight for Arrakis. In the **Dune City** mod, you also run a city. Your factories and neighbourhoods share the same power grid, and taxes help pay for your army.

[Play in your browser](https://dunelegacy.com/play/) · [Download for Windows, macOS or Linux](https://github.com/dunecity-project/dunecity/releases/latest) · [How to play](HOWTOPLAY.md)

Game data is bundled. You don't need to download Dune II separately.

## Start a game

- **Classic Campaign** opens with the Vanilla mod selected. Choose a house or switch mods to try a different campaign.
- **Dune City Campaign** combines city building with combat.
- **Sega Campaigns** plays the ROM hacks of the Mega Drive's Dune: all 17 campaigns of the Razor Missions series and the five of M3tro's Full Version, with their own units, maps, terrain graphics, enemy AI, sounds and music.
- The **Tournament Edition** mod brings the Mega Drive's player-versus-player hack by r57shell and Slava, with its 25 duel maps. Pick it in **Custom Game**, online or against the computer.
- **Random Skirmish** generates a map. **Custom Game** lets you pick one, set up teams and choose who controls each house. You can also spectate a match between [computer players](AI_BOTS_GUIDE.md).
- **Play Online** lets you host or join a game. In **Classic Campaign**, choose **Online co-op** to share a house. Tornie, Jericho and ArcaKev also offer **Online faction co-op**, where allies command separate bases.
- Open **Editors** to make maps and edit game assets, including [Dune2R artwork](docs/dune2r-local-art.md).

A link can open one of these screens directly: `https://dunelegacy.com/play/?open=razor`, `fullversion`, `tournament`, `dunecity`, `campaign`, `custom` or `online`. Add `&lang=ru` (or `de`, `fr`, `es`, `en`) to set the language of someone who has not played before. On the desktop, start the game with `--Open=razor`.

## Try city building

1. Open **Custom Game**, choose **SP Maps** and select `2P - 192x192 - City`.
2. On the player setup screen, choose **Dune City** from the **Mod** list and start the game.
3. Both players start with a working city. Find a patch of rock near a road and add a residential zone. Each zone takes up a 2×2 square.
4. Connect homes, shops and industry by road. Keep industry away from homes to limit pollution, and keep spare power available so your zones can grow.

Open **City Budget** to set the tax rate and police funding. Higher taxes bring in more credits but slow growth. The [player guide](HOWTOPLAY.md) covers city growth, research, upgrades and combat.

## Play with AI

On desktop, open **Connect Your AI** to [set up a language model](docs/ai-models.md). You can play against it, watch it play or let it build for you in an offline campaign. When the model controls a house, it plans construction, production and research while QuantBot commands the army and harvesters.

[Dune Bench](docs/dune-bench/AGENTS.md) runs headless matches to test a model and the software that connects it to the game. The simulation pauses while the model thinks. The [setup guide](https://dunelegacy.com/dune-bench-harness.html) starts with two short games you can run without an AI account.

## Build and contribute

See the [desktop build guide](BUILD.md) or [browser build guide](WEB_BUILD.md) for dependencies and platform instructions. Native and browser builds both need the pinned SDK headers. From the repository root, run this before configuring CMake.

```sh
npm ci --ignore-scripts --prefix platform/web
```

To run the [game scenarios](scenarios/README.md), configure a native build with `-DDUNECITY_BUILD_TESTS=ON`. After building, run `ctest --test-dir build -L scenario --output-on-failure`, replacing `build` with your build directory. Open pull requests against `main`.

## Contributors

**DuneCity** — VR49, ggtothemax and tournie.

**Original Dune Legacy contributors** — Stefan van der Wel, Anthony Cole, Richard Schaller, Olaf van der Spek, Raal Goff, Stefen Hendriks (random map generator) and Félix Medrano (Spanish translation).

## License

The game code is licensed under the [GNU General Public License](COPYING), version 2 or later. See [AUTHORS](AUTHORS) for notes on maps, graphics and sound.
