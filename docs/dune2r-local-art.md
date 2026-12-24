# Local art in Dune2R

In the Dune2R EditoR, open **Local art / terrain**. A local import belongs to the current player profile. The game copies the selected art, so you can move your original files after import. Workshop revisions use a separate directory.

## Redraw a classic unit

Choose **Dune2R (bundled)** in the asset editor’s mod list, then **Local art / terrain**. A draft like “1” can have no packaged units. The packaged animation controls only list complete mounted units. You do not need to create a mod copy or install an animation pack to browse classic facings.

If you see only **Save Version** with no **Local art / terrain** button, your build predates local import. The export workflow also requires a build with **Export PNG**.

1. Use the DOS Dune II data files from your own installation. The game reads the unit sheets from `UNITS.SHP`, `UNITS1.SHP` and `UNITS2.SHP` through its normal data loader. You do not need a separate extractor.
2. Pick the unit, house and facing. The classic preview on the left is the redraw reference. **All houses** uses Harkonnen colors for this preview. **Missing** means the selected replacement slot is free.
3. Choose **Export PNG**, select an existing writable local folder and press **Save Here**. Each export creates a fresh numbered subfolder. The editor puts the path to `frame-0.png` in the import box. The PNG is the native-size, house-colored game reference with transparency and any turret composited as in the preview.
4. For **Movement**, the folder contains one PNG per classic sheet row for that facing. Other states export the first reference frame. The reference is not a separate classic animation for every remastered state. Units with four directions reuse the game’s facing rules.
5. Redraw in a PNG editor such as Krita or GIMP. Preserve the transparent background and keep the unit centered. Save the edited PNG, use **Browse** if you saved it elsewhere, and choose **Import Asset**. Compare both sides before adjusting scale. Importing one PNG supplies a still. To play several frames, prepare a unit pack as described below.

Export and import are local. Neither action uploads the DOS art or your redraw.

## Single sprites

1. Select the unit, house, animation state and facing. “All houses” supplies a shared slot. A slot can be populated even when the installed packs have no art for it.
2. Choose **Browse**, select a local PNG, and press **Import Asset**. The left preview shows the classic facing. The right preview shows the mounted replacement.
3. Enter a scale multiplier from 0.1 to 8 and choose **Save Scale**. A single sprite retains its aspect ratio and stays centered on its anchor. **Reset Scale** restores the pack’s default size. Without a pack, scale 1 matches the classic sprite in a mission. The scale applies to the selected slot and persists across missions.

The single-sprite importer accepts still PNGs up to 2048 × 2048 and 16 MiB. For animation, arrange the frames in a PNG atlas and describe the grid, direction, frame count and timing in a pack manifest.

## Packs

Browse to a local **unit.ini**, **building.ini** or **tile.ini**, then choose **Import Asset**. The manifest identifies its own asset and house. The editor validates the referenced images, stages a complete copy and switches the local mount only after validation succeeds. The comparison window lets you select the supplied animation, terrain mask or vehicle interaction. Units and structures use their runtime geometry. Terrain always fills one map tile.

Use the bundled [sand manifest](../mods/Dune2R/graphics_hd/terrain/sand/tile.ini) or [gravel manifest](../mods/Dune2R/graphics_hd/terrain/gravel/tile.ini) as a terrain template. Unit sections follow the pattern `Movement.south_east`. Structure sections follow `State.Idle`. Images must be ordinary PNG files inside the selected manifest directory. Pack imports support atlas PNGs up to 4096 × 4096 and 32 MiB per file. An invalid replacement leaves the previous installation active.

## Mission terrain

Sand, gravel and ordinary spice have ambient clips. Ground vehicles can also disturb gravel as they enter a visible tile. Unexplored or fogged tiles, roads and structure-covered tiles are excluded from ambient scheduling. Missing enhanced art falls back to the game's scaled classic terrain. Outside an active clip, the corresponding still supplies the tile image.

Open **Terrain Options** in the local editor. Class selection gives each eligible material equal probability before choosing a tile of that material. Mixed selection gives each eligible tile equal probability. Maximum active controls simultaneous ambient clips. Interval controls the minimum time between starts and the cooldown after a tile finishes. FPS zero uses each clip's own timing. Vehicle disturbances have a separate cap and cooldown. These settings affect presentation only.

The game prepares terrain stills and atlases, unit sprites and imported building pages before play. The existing optional cinematic building packages retain their bounded streaming cache. Terrain masks use north/east/south/west bits 1/2/4/8. The supplied 192-pixel art preserves the outer 16 pixels in every frame, including the transition back to the still.

Run `python scripts/check-dune2r-terrain.py` to validate the bundled PNGs. With a native build configured for scenarios, run `ctest --test-dir build -R dune2r_local_art --output-on-failure` to exercise local import and scaling, tank movement over gravel, and mod isolation.
