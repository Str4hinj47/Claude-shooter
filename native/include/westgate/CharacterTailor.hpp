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

enum class CivilianArchetypeKind : uint8_t {
  UrbanCasual = 0,    // civilian.glb     (6 variants)
  StreetFlannel = 1,  // delivery.glb     (5 variants)
  CorporateExec = 2,  // business.glb     (5 bare-hand civilian variants)
  CoastalAthlete = 3, // sports.glb       (4 variants: 1 beach swimmer + 3 clothed joggers)
  HarborTrades = 4,   // construction.glb (3 variants)
  FireRescue = 5,     // firefighter.glb  (2 variants)
};

struct CivilianVariantDef {
  CivilianArchetypeKind archetype;
  int variantIdx;
  const char* id;
  const char* name;
  const char* primaryHex;   // Jacket / Flannel / Suit / Singlet / Workshirt / Turnout
  const char* secondaryHex; // Inner shirt / Tie / Shorts stripe
  const char* pantsHex;     // Jeans / Chinos / Shorts / Bunker pants
  const char* shoeHex;      // Sneakers / Work boots / Oxfords
  const char* headgearHex;  // Beanie / Hardhat / Fire helmet
  const char* skinHex;      // Multi-ethnic human skin target (Fitzpatrick I-VI)
  const char* hairHex;      // Hair / beard tone
  const char* clothPackId;  // Photogrammetry fabric scan ("suit_wool", "suit_twill", "suit_linen", "shirt_cotton")
  bool clothedTorso;        // For CoastalAthlete: true = running singlet + sneakers, false = beach boardshorts
};

/**
 * Bespoke Julian Voss (business.glb / m005) & Living-City Civilian PBR Tailoring pipeline:
 *  - Crease-aware Float32 smooth normal reconstruction (56 deg)
 *  - 3-pass Laplacian shoulder/sleeve skin-weight diffusion (Spine1..UpperArm)
 *  - Real CC0 cloth PBR tailoring (suit_wool, suit_twill, suit_linen, shirt_cotton)
 *  - 25 multi-ethnic, district-aware Civilian PBR wardrobe & skin/hair variants across 6 rigged GLBs
 */
class CharacterTailor {
 public:
  static const std::vector<VossSuitPresetDef>& suitPresets();
  static const VossSuitPresetDef& findSuitPreset(const std::string& id);

  static const std::vector<CivilianVariantDef>& civilianVariants();
  static int civilianVariantCount(CivilianArchetypeKind archetype);
  static const CivilianVariantDef& findCivilianVariant(CivilianArchetypeKind archetype, int variantIdx);

  /** Upgrade quantized character normals to smooth crease-aware Float32 normals in-place. */
  static void upgradeCharacterNormals(GltfModel& model, float creaseDeg = 56.0f);

  /** Smooth harsh 1-bone shoulder/sleeve weights across Spine1/Spine2/Clavicle/UpperArm. */
  static void smoothSuitShoulderWeights(GltfModel& model);

  /** Generalized smooth normals + shoulder weights + skin/hair/opacity PBR setup for any humanoid GLB. */
  static void polishCharacterModel(GltfModel& model);

  /** Seam-locked, boundary-locked Skinned Phong Tessellation (4x triangles, zero UV/socket seam splits). */
  static void subdivideSkinnedCharacterMesh(GltfModel& model, float phongAlpha = 0.40f);

  /** Generate 3D multi-layered curved anisotropic hair strands rigged to scalp skin joints on business.glb. */
  static void appendVolumetricHairCrown(GltfModel& bizModel);

  /** Apply upgradeCharacterNormals + smoothSuitShoulderWeights + Phong tessellation + 3D hair to business.glb. */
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

  /**
   * Synthesize a bespoke 512x512 PBR civilian outfit + matched multi-ethnic skin & hair tone
   * onto `outModel` starting from a `polishedBaseModel` of the matching archetype.
   */
  static void applyCivilianTailoring(
    const GltfModel& polishedBaseModel,
    GltfModel& outModel,
    const std::filesystem::path& publicDir,
    CivilianArchetypeKind archetype,
    int variantIdx
  );
};

} // namespace westgate
