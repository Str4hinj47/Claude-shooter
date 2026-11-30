# Vehicle realism sweep — verdicts (22 kinds)

Evidence: `/tmp/cap_*.png` captures (3-quarter, chase rig scaled to vehicle bulk) plus the contact
sheets `model-review/cars/*.png`. All fixes are in-engine (shader + loader + material tagging).

| # | Vehicle | Verdict | Notes |
|---|---------|---------|-------|
| 0 | Police cruiser | **Cartoon-flagged** | Black/white split reads correctly now (livery texture was only a 256x128 plate), but the body is low-poly with hard panel facets. Needs a better source model. |
| 1 | Taxi | Realistic | Yellow cab, clean panels, correct roof sign. |
| 2 | Sedan | Realistic | Neutral body, correct glass/rim split. |
| 3 | Mustang | Realistic | Blue paint, chrome trim, dark grille read correctly after the paint-spec fix. |
| 4 | Ferrari 458 | Realistic | Red now stays red (hood `srgba(204,23,72)`, flank `srgba(100,5,12)`). |
| 5 | Range Rover | Realistic | |
| 6 | Speedboat | Realistic | Navy hull, red waterline, chrome rails. |
| 7 | Cruiser boat (RIB) | Realistic | White tubes/rub strake read correctly. |
| 8 | Helicopter (Bell 407) | Realistic | Red/white livery, glass canopy. |
| 9 | Ambulance | Realistic-ish | Atlas texture had no UVs and sprayed atlas noise (it rendered pink); now flat white with the correct base colour. No red graphics — flagged as a livery gap, not a model gap. |
| 10 | Firetruck | Realistic-ish | Red box body, black cab glass. No ladder/gold striping — livery gap. |
| 11 | Delivery van | Realistic-ish | Off-white box van, correct proportions. Livery gap. |
| 12 | Semi (Peterbilt) | Realistic | Red cab, long trailer. |
| 13 | Audi | Realistic | |
| 14 | Challenger | Realistic | |
| 15 | R8 | Realistic | |
| 16 | Golf | Realistic | |
| 17 | Mercedes | Realistic | |
| 18 | Offroad (Baja) | Realistic | Red 4x4, aux lights, chunky tyres. |
| 19 | Kraz 6x6 | Realistic-ish | Red heavy truck, black bed. Utilitarian panels are blocky by design. |
| 20 | Prop plane (Skyhawk) | Realistic | Red/white, spinning prop, gear. |
| 21 | Executive jet (G650) | Realistic | Red fuselage, swept wing. |

## In-engine fixes applied
- Albedo 0.55x + paint-hue-tinted clearcoat + paint-tinted attenuated IBL specular; post-lighting
  chroma restore 1.45 (kills the blue-sky wash that turned red cars magenta).
- Rim/chrome reflection balanced (0.58/0.34, 0.92/0.16).
- Vertical AO gradient baked into vehicle vertex colours (sill 0.58 -> roof 1.0).
- Split GLB normals welded between coincident vertices agreeing within 35 degrees (hard panel gaps
  stay hard).
- Atlas/palette "livery" textures with no TEXCOORD_0 now fall back to the image mean colour, with
  authored livery colours for the branded vehicles (firetruck red, ambulance white, van off-white).
- Chase camera and garage orbit scale with vehicle bulk, so trucks/aircraft are no longer cropped.

## Outstanding (needs source assets, not shaders)
- Police cruiser body geometry (faceted, low-poly).
- Real livery/decal textures for ambulance, firetruck, delivery van (their GLBs ship atlas images
  with no UVs, so nothing can be mapped).
