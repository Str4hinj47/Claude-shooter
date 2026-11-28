#pragma once

#include "westgate/GltfAssetLoader.hpp"
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace westgate {

struct VossSuitPresetDef {
  const char* id;
  const char* name;
  const char* subtitle;
  const char* suitHex;
  const char* shirtHex;
  const char* tieHex;
  const char* gloveHex;
  const char* gloveLabel;
  const char* shoeHex;
};

/**
 * Bespoke Julian Voss (business.glb / m005) protagonist pipeline:
 *  - Crease-aware Float32 smooth normal reconstruction (56 deg)
 *  - 3-pass Laplacian shoulder/sleeve skin-weight diffusion (Spine1..UpperArm)
 *  - Real CC0 cloth PBR tailoring (suit_wool, suit_twill, suit_linen, shirt_cotton)
 *  - Matte kidskin leather assassin gloves with knuckle creases & wrist seam
 *  - Fibrous matte hair alpha-cutout & organic head skin PBR tuning
 */
class CharacterTailor {
 public:
  static const std::vector<VossSuitPresetDef>& suitPresets();
  static const VossSuitPresetDef& findSuitPreset(const std::string& id);

  /** Upgrade quantized character normals to smooth crease-aware Float32 normals in-place. */
  static void upgradeCharacterNormals(GltfModel& model, float creaseDeg = 56.0f);

  /** Smooth harsh 1-bone shoulder/sleeve weights across Spine1/Spine2/Clavicle/UpperArm. */
  static void smoothSuitShoulderWeights(GltfModel& model);

  /** Apply upgradeCharacterNormals + smoothSuitShoulderWeights + material tuning to base business.glb. */
  static void polishBaseBusinessman(GltfModel& bizModel);

  /**
   * Synthesize tailored suit, cotton shirt, silk tie, dress shoes & matte kidskin leather gloves
   * onto `outModel` starting from an untailored `polishedBaseModel`.
   */
  static void applyBusinessSuitTailoring(
    const GltfModel& polishedBaseModel,
    GltfModel& outModel,
    const std::filesystem::path& publicDir,
    const std::string& presetId
  );
};

} // namespace westgate
