# Scenario 10: World creator coasts

**Status:** ready  
**Last verified:** 2026-12-12, steps 1 to 7 run in full, then 4 to 6 again on the settled-spin readout; 2026-12-23, steps 1, 2 and 7 without the resize, and the wheel in step 8 with and without Shift; the coasts in step 8 and steps 9 and 10 not rerun since the readout landed

New Game generates a random planet, and its coasts read right from orbit. Quick Start's planet is pre-generated, so it doesn't exercise worldgen changes; use this.

---

## Steps

Launch `world-sim --background --no-settings` (RelWithDebInfo); the dev server is on 127.0.0.1:8081. `/api/state?what=scene` reads `state` (1 generating, 2 ready) and `globe`.

1. Click Enter Expedition (`btn_enter_expedition`): the main menu.
2. Click New Game (`menu_new_game`), then Confirm Scenario (`btn_scenario_confirm`), then the crew step's Generate (`btn_party_generate`): Generate Planet, step 03 / 03, Earth-Like selected, a random seed filled in.
3. In Planet Properties, the Axial Tilt row sits below Rotation and reads 23.4 deg. Its slider has no element id; it is the fifth slider in the panel.
4. Under Rotation (0.95), the actual day (`rotation_actual`) reads Now 23.93 h sidereal, 24.00 h solar; under Axial Tilt (`tilt_actual`) it reads Now 23.4 deg, year 365.3 d.
5. Drag the Axial Tilt handle to the right end: 180.0 deg, and the actual day reads Now 23.93 h sidereal, 23.87 h solar (the planet spins backwards, so its solar day is shorter), and `tilt_actual` reads Now 180.0 deg, year 365.3 d.
6. Click Earth-Like: Axial Tilt is back to 23.4 deg and the actual day to 24.00 h solar.
7. Click Generate (`btn_wc_generate`): a progress strip, then `state` 2 and `globe` true; the Terrain tab shows the globe and the footer reads World ready. The whole globe is inside the stage, with a gap above and below it, and after resizing the window it still is.
8. Zoom onto a coast (pointer `move` over the globe first, then `scroll`): land, then a light-blue shallow band, then deep blue. No thin green ring in the water outside the band, and no hexagonal outlines on coasts or inland seas. With Shift held (`ev=keydown,shift` before the scroll, `ev=keyup,shift` after) the wheel zooms the same.
9. Click Advanced (`advanced_toggle`), pick Default 1024 in the resolution select, then Random (`btn_randomize`) and Regenerate (`btn_wc_regenerate`): a new planet; step 8 holds on it too.
10. Drag the Axial Tilt handle to the right end (180.0 deg) and click Regenerate: the generation completes, `state` 2 and `globe` true, and the footer reads World ready.
11. Drag the globe round in a full circle: the light stays up and to the right, and never jumps.
