# Recreate the screenshots

On Windows, build the Debug GUI and tests with `tools\build_gui.cmd --ci --offline --with-lupdate`. From the project root run `ctest --test-dir build/win-debug -R "^gui_helpPlaces$" --output-on-failure`. This offscreen test generates a temporary query-v1 Library and saves `quick-start.png` and `catalog.png` in `.cache/t095/`. Inspect both images, then copy them into `docs/user/gui/images/`. Rebuild `am-gui` to refresh the installed guide. Run `gui_helpViewer` to inspect the guide itself.
