import { useEffect, useRef, useState } from "react";
import {
  ArrowLeft,
  ArrowUpRight,
  BookOpen,
  Car,
  Check,
  Coins,
  Compass,
  Cpu,
  Crosshair,
  Download,
  EyeOff,
  Footprints,
  Ghost,
  Lock,
  RotateCcw,
  Shield,
  Shuffle,
  Skull,
  Target,
  User,
  Volume2,
  Wrench,
} from "lucide-react";
import {
  getMissionLetter,
  getStoryClearedCount,
  isStoryChapterCompleted,
  isStoryChapterUnlocked,
  MISSIONS,
  OPEN_WORLD_MISSION,
  STORYLINE_CHAPTERS,
  type MissionDef,
  type StoryChapterDef,
} from "../game/story";
import { SURVEILLANCE_CONTRACTS } from "../game/city/ContractSurveillance";
import { reinforcementBudget } from "../game/missionDirection";
import { characterPreview, getSuitPreset, SUIT_PRESETS, type CharacterDef } from "../game/characters";
import { CarPreview3D } from "./CarPreview3D";
import { WeaponOutlineSvg } from "./WeaponOutlineSvg";
import {
  canAfford,
  DEFAULT_APPEARANCE,
  DEFAULT_WEAPON_CONFIGS,
  DIFFICULTY_PROFILES,
  getCarCustomConfig,
  getMissionConsequences,
  getPlayerStats,
  getUpgradeLevel,
  getWeaponCustomConfig,
  getWeaponModEffects,
  loadSpeedPenalty,
  swayFactor,
  previewMissionBaseReward,
  UPGRADES,
  type CurrencyKey,
  type DifficultyMode,
  type SaveData,
  type SoldierAppearance,
  type UpgradeCategory,
  type WeaponCustomConfig,
  type WeaponSlotId,
  weaponCarryKg,
} from "../game/progression";
import { CARS, PAINT_COLORS, type CarId } from "../game/vehicles/catalog";
import { BODY_STAT_DEFS, sanitizeBodyStats, xpForNextBodyLevel } from "../game/bodyStats";
import {
  WEAPONS,
  WEAPON_MAG_OPTS,
  WEAPON_MUZZLE_OPTS,
  WEAPON_OPTIC_OPTS,
  WEAPON_PART_FINISHES,
  WEAPON_RETICLE_COLORS,
  WEAPON_UNDERBARREL_OPTS,
} from "../character/rifle";
import { DossierShell, TacticalButton } from "./ui/VectorFrame";

export type Screen = "home" | "missions" | "upgrades" | "customize" | "garage" | "controls" | "playing";

const KEYS: [string, string][] = [
  ["W A S D", "Move"],
  ["MOUSE", "Aim / Look"],
  ["LMB", "Fire (Reveals Holstered)"],
  ["RMB", "Aim Down Sights (Reveals Holstered)"],
  ["SCROLL", "Switch Weapon / Zoom Optic (ADS)"],
  ["TAB (HOLD)", "Weapon Wheel (Move Mouse to Pick)"],
  ["H", "Holster / Draw Weapon"],
  ["1 – 5", "Direct Weapon Slot (1 Pistol · 2–5 Long Guns)"],
  ["F", "Interact / Enter & Exit Vehicle or Boat"],
  ["G", "Carry Body / Stash in Trunk / Dump at Sea / Start Activity"],
  ["M", "Full Tactical Map (Westgate Bay)"],
  ["↑ / P", "Pull Up / Answer SkyPhone"],
  ["CTRL / C", "Toggle Stealth Crouch / Cycle Vehicle Camera"],
  ["B", "Binoculars / Cycle Weather"],
  ["T", "Cycle Time of Day"],
  ["V", "Silent Takedown"],
  ["SHIFT", "Sprint (Loud)"],
  ["SPACE", "Jump"],
  ["R", "Reload"],
  ["Q / E", "Lean Left / Right (On Foot) · Left / Right Blinkers (Driving)"],
  ["O / ~", "Showcase Orbit Camera"],
  ["ESC", "Pause / Sector Dispatch"],
];

const UPGRADE_TABS: { id: UpgradeCategory; label: string }[] = [
  { id: "weapons", label: "Weapons" },
  { id: "armour", label: "Armour" },
  { id: "stealth", label: "Stealth" },
  { id: "precision", label: "Precision" },
];

export function CurrencyInline({
  kind,
  amount,
  compact = false,
}: {
  kind: CurrencyKey;
  amount: number;
  compact?: boolean;
}) {
  const Icon = kind === "credits" ? Coins : kind === "intel" ? Cpu : Wrench;
  const color =
    kind === "credits" ? "text-[#e5a93c]" : kind === "intel" ? "text-[#38bdf8]" : "text-[#fb923c]";
  const label = kind === "credits" ? "CR" : kind === "intel" ? "INT" : "SLV";
  return (
    <span
      className={`inline-flex items-center gap-1.5 font-mono tabular-nums ${
        compact ? "text-[11px]" : "text-xs"
      }`}
    >
      <Icon className={`${compact ? "size-3.5" : "size-4"} ${color}`} />
      <span className="font-bold text-[#f2efe9]">{amount}</span>
      <span className="text-[10px] tracking-widest text-[#8a909e]">{label}</span>
    </span>
  );
}

interface MenuShellProps {
  screen: Exclude<Screen, "playing">;
  setScreen: (s: Exclude<Screen, "playing">) => void;
  save: SaveData;
  selectedMission: MissionDef;
  setSelectedMissionId: (id: number) => void;
  selectedChapter: StoryChapterDef;
  setSelectedChapterNum: (num: number) => void;
  nextMission: MissionDef;
  nextStoryChapter: StoryChapterDef;
  unlockThreshold: number;
  ghostCount: number;
  affordableCount: number;
  characterId: string;
  selectedCharacter: CharacterDef;
  upgradeTab: UpgradeCategory;
  setUpgradeTab: (t: UpgradeCategory) => void;
  customTab: "operator" | "colors" | "gear";
  setCustomTab: (t: "operator" | "colors" | "gear") => void;
  onStartMission: (m: MissionDef) => void;
  onStartStoryChapter: (ch: StoryChapterDef) => void;
  onSelectCharacter: (id: string) => void;
  onBuyUpgrade: (id: string) => void;
  onSelectWeapon: (idx: number) => void;
  onUpdateWeaponConfig: (weaponId: WeaponSlotId, patch: Partial<WeaponCustomConfig>) => void;
  onResetWeaponConfig: (weaponId: WeaponSlotId) => void;
  onFocusWeaponBench: (focus: boolean) => void;
  onUpdateAppearance: (patch: Partial<SoldierAppearance>) => void;
  onRandomizeAppearance: () => void;
  onSetDifficulty: (mode: DifficultyMode) => void;
  onBuyCar: (carId: CarId) => void;
  onSelectCar: (carId: CarId, paintHex?: string | null) => void;
  onDownloadGlb: () => void;
  onResetSave: () => void;
  onMarkPrologueSeen: () => void;
  onOpenEvidenceWall: () => void;
}

export function MenuShell({
  screen,
  setScreen,
  save,
  selectedMission,
  setSelectedMissionId,
  selectedChapter,
  setSelectedChapterNum,
  nextMission: _nextMission,
  nextStoryChapter,
  unlockThreshold: _unlockThreshold,
  ghostCount,
  affordableCount,
  characterId: _characterId,
  selectedCharacter,
  upgradeTab,
  setUpgradeTab,
  customTab: _customTab,
  setCustomTab: _setCustomTab,
  onStartMission,
  onStartStoryChapter,
  onSelectCharacter: _onSelectCharacter,
  onBuyUpgrade,
  onSelectWeapon,
  onUpdateWeaponConfig,
  onResetWeaponConfig,
  onFocusWeaponBench,
  onUpdateAppearance,
  onRandomizeAppearance,
  onSetDifficulty,
  onBuyCar,
  onSelectCar,
  onDownloadGlb,
  onResetSave,
  onMarkPrologueSeen,
  onOpenEvidenceWall,
}: MenuShellProps) {
  const prologueAudioRef = useRef<HTMLAudioElement | null>(null);
  const [prologuePlaying, setProloguePlaying] = useState(false);
  const [replayingPrologue, setReplayingPrologue] = useState(false);
  const showPrologue = !save.prologueSeen || replayingPrologue;

  useEffect(() => {
    if (!showPrologue) {
      if (prologueAudioRef.current) {
        prologueAudioRef.current.pause();
        prologueAudioRef.current = null;
      }
      return;
    }
    const audio = new Audio("/audio/story/voss_prologue.mp3");
    audio.volume = 0.88;
    audio.onplay = () => setProloguePlaying(true);
    audio.onended = () => setProloguePlaying(false);
    audio.onpause = () => setProloguePlaying(false);
    prologueAudioRef.current = audio;
    void audio.play().catch(() => {
      // Browser autoplay may require a click — handled by the "Play Briefing" button
    });
    return () => {
      audio.pause();
      if (prologueAudioRef.current === audio) prologueAudioRef.current = null;
    };
  }, [showPrologue]);

  const dismissPrologue = () => {
    if (prologueAudioRef.current) {
      prologueAudioRef.current.pause();
      prologueAudioRef.current = null;
    }
    setReplayingPrologue(false);
    if (!save.prologueSeen) onMarkPrologueSeen();
  };

  const replayPrologueAudio = () => {
    const audio = prologueAudioRef.current ?? new Audio("/audio/story/voss_prologue.mp3");
    audio.volume = 0.88;
    audio.currentTime = 0;
    audio.onplay = () => setProloguePlaying(true);
    audio.onended = () => setProloguePlaying(false);
    audio.onpause = () => setProloguePlaying(false);
    prologueAudioRef.current = audio;
    void audio.play().catch(() => {});
  };

  const storyClearedCount = getStoryClearedCount(save);
  const totalStoryChapters = STORYLINE_CHAPTERS.filter((c) => c.chapter > 0).length;
  const activeSurvContract =
    selectedChapter.kind === "surveillance" && selectedChapter.surveillanceId
      ? SURVEILLANCE_CONTRACTS.find((c) => c.id === selectedChapter.surveillanceId)
      : undefined;
  const activeMissionDef =
    selectedChapter.kind === "mission" && selectedChapter.missionId !== undefined
      ? MISSIONS.find((m) => m.id === selectedChapter.missionId) ?? selectedMission
      : selectedMission;
  const stats = getPlayerStats(save);
  const bodyStats = sanitizeBodyStats(save.bodyStats);
  const [garageCarId, setGarageCarId] = useState<CarId>(save.selectedCar);
  const [armoryMode, setArmoryMode] = useState<"bench" | "upgrades" | "body">("bench");
  const featuredCar = CARS.find((c) => c.id === garageCarId) ?? CARS[0];
  const featuredOwned = save.ownedCars.includes(featuredCar.id);
  const featuredActive = save.selectedCar === featuredCar.id;
  const featuredPaint = save.carPaints[featuredCar.id] ?? featuredCar.color;
  const featuredCustom = getCarCustomConfig(save, featuredCar.id);
  const activeWeaponSpec = WEAPONS[save.selectedWeapon] ?? WEAPONS[0];
  const activeWeaponCfg = getWeaponCustomConfig(save, activeWeaponSpec.id);
  const activeSuit = getSuitPreset(save.appearance.suitPreset);
  const activeWeaponMods = getWeaponModEffects(activeWeaponCfg);
  // the full combat load he'd carry into the field with this primary and this kit
  const activeCarryKg = weaponCarryKg(
    activeWeaponSpec,
    activeWeaponCfg,
    Math.round(activeWeaponSpec.magSize * activeWeaponMods.magMult),
    activeWeaponSpec.reserveMax,
  );
  const activeSprintLoss = loadSpeedPenalty(activeCarryKg, true);
  const activeWalkLoss = loadSpeedPenalty(activeCarryKg, false);
  const carryKgFor = (idx: number) => {
    const spec = WEAPONS[idx];
    if (!spec) return 0;
    const cfg = getWeaponCustomConfig(save, spec.id);
    return weaponCarryKg(spec, cfg, Math.round(spec.magSize * getWeaponModEffects(cfg).magMult), spec.reserveMax);
  };

  const navItems: {
    id: Exclude<Screen, "playing">;
    num: string;
    label: string;
    badge?: string;
    icon: React.ComponentType<{ className?: string }>;
  }[] = [
    { id: "home", num: "00", label: "Overview", icon: Compass },
    { id: "missions", num: "01", label: "Contracts", icon: Crosshair },
    {
      id: "upgrades",
      num: "02",
      label: "Armory",
      badge: affordableCount > 0 ? `${affordableCount}` : undefined,
      icon: Shield,
    },
    { id: "customize", num: "03", label: "Wardrobe", badge: `${SUIT_PRESETS.length}`, icon: User },
    { id: "garage", num: "04", label: "Motorpool", badge: `${save.ownedCars.length}`, icon: Car },
    { id: "controls", num: "05", label: "Manual", icon: BookOpen },
  ];

  const isHeavyBackdrop = screen === "missions" || screen === "controls" || screen === "garage";

  return (
    <div className="pointer-events-none absolute inset-0 flex flex-col">
      {/* Architectural backdrop vignette & blueprint grid */}
      <div
        className={`absolute inset-0 -z-0 transition-all duration-300 ${
          isHeavyBackdrop
            ? "voss-grid-bg bg-[#07080b]/90 backdrop-blur-sm"
            : "bg-[linear-gradient(100deg,rgba(7,8,11,0.94)_0%,rgba(7,8,11,0.72)_42%,rgba(7,8,11,0.12)_76%,rgba(7,8,11,0.35)_100%)]"
        }`}
      />
      {/* Subtle right-side spotlight stage framing */}
      {!isHeavyBackdrop && (
        <div className="pointer-events-none absolute inset-y-8 right-8 hidden w-[42%] border-r border-t border-white/[0.06] lg:block">
          <div className="absolute right-0 top-0 h-3 w-3 border-r-2 border-t-2 border-[#ff3b30]/70" />
          <div className="absolute bottom-0 right-0 h-3 w-3 border-b-2 border-r-2 border-white/25" />
        </div>
      )}

      {/* ================= PERSISTENT TOP COMMAND STRIP ================= */}
      <header className="pointer-events-auto relative z-20 flex items-center justify-between gap-2 border-b border-white/10 bg-[#07080b]/88 px-4 py-2.5 backdrop-blur-md lg:px-6">
        <div className="flex shrink-0 items-center gap-2.5">
          {screen !== "home" && (
            <button
              onClick={() => setScreen("home")}
              className="inline-flex cursor-pointer items-center gap-1 border border-white/15 bg-white/[0.04] px-2 py-1 font-mono text-[10px] font-bold uppercase tracking-[0.14em] text-[#f2efe9] transition hover:border-[#ff3b30] hover:text-[#ff3b30]"
            >
              <ArrowLeft className="size-3" />
              Back
            </button>
          )}
          <button
            onClick={() => setScreen("home")}
            className="flex cursor-pointer items-center gap-2 text-left"
          >
            <span className="inline-flex h-6 w-6 shrink-0 items-center justify-center bg-[#ff3b30] font-display text-base font-extrabold tracking-tight text-[#07080b]">
              V
            </span>
            <div>
              <div className="font-display text-base font-extrabold uppercase leading-none tracking-[0.1em] text-[#f2efe9] xl:text-lg">
                VOSS <span className="text-[#ff3b30]">//</span> BLACK CONTRACT
              </div>
              <div className="hidden font-mono text-[8px] uppercase tracking-[0.22em] text-[#8a909e] xl:block">
                Sector 04 · Westgate Cell
              </div>
            </div>
          </button>
        </div>

        {/* Horizontal AAA Top Tab Navigation */}
        <nav className="hidden min-w-0 flex-1 items-center justify-center gap-0.5 overflow-x-auto lg:flex">
          {navItems.map((item) => {
            const active = screen === item.id;
            const Icon = item.icon;
            return (
              <button
                key={item.id}
                onClick={() => setScreen(item.id)}
                className={`relative flex shrink-0 cursor-pointer items-center gap-1.5 px-2 py-1.5 font-mono text-[10px] font-bold uppercase tracking-[0.11em] transition xl:px-2.5 ${
                  active
                    ? "text-[#f2efe9]"
                    : "text-[#8a909e] hover:text-[#f2efe9]"
                }`}
              >
                <span className="hidden text-[9px] text-[#ff3b30] 2xl:inline">{item.num}</span>
                <Icon className="size-3" />
                <span>{item.label}</span>
                {item.badge && (
                  <span className="bg-white/10 px-1 py-0.5 text-[8px] text-[#e5a93c]">
                    {item.badge}
                  </span>
                )}
                {active && (
                  <span className="absolute inset-x-1.5 -bottom-[11px] h-[2px] bg-[#ff3b30]" />
                )}
              </button>
            );
          })}
        </nav>

        {/* Inline Ledger */}
        <div className="flex shrink-0 items-center divide-x divide-white/10 border border-white/10 bg-[#0d0f15] px-2 py-1">
          <div className="pr-2">
            <CurrencyInline kind="credits" amount={save.currencies.credits} compact />
          </div>
          <div className="px-2">
            <CurrencyInline kind="intel" amount={save.currencies.intel} compact />
          </div>
          <div className="pl-2">
            <CurrencyInline kind="salvage" amount={save.currencies.salvage} compact />
          </div>
        </div>
      </header>

      {/* Secondary compact nav bar for <lg viewports */}
      <nav className="pointer-events-auto relative z-20 flex items-center gap-1 overflow-x-auto border-b border-white/10 bg-[#090a0f]/90 px-5 py-1.5 lg:hidden">
        {navItems.map((item) => {
          const active = screen === item.id;
          return (
            <button
              key={item.id}
              onClick={() => setScreen(item.id)}
              className={`shrink-0 cursor-pointer px-3 py-1 font-mono text-[10px] font-bold uppercase tracking-[0.18em] transition ${
                active
                  ? "border-b-2 border-[#ff3b30] text-[#f2efe9]"
                  : "text-[#8a909e] hover:text-[#f2efe9]"
              }`}
            >
              <span className="mr-1 text-[#ff3b30]">{item.num}</span>
              {item.label}
            </button>
          );
        })}
      </nav>

      {/* ================= SCREEN: HOME (ASYMMETRIC EDITORIAL TERMINAL) ================= */}
      {screen === "home" && (
        <div className="relative z-10 flex flex-1 flex-col justify-between px-6 py-6 lg:px-12 lg:py-8">
          <div className="flex flex-1 items-center justify-between gap-8">
            <div className="pointer-events-auto flex w-full max-w-[540px] flex-col gap-6">
              {/* Editorial Masthead */}
              <div>
                <div className="flex items-center gap-3 font-mono text-[10px] font-bold uppercase tracking-[0.32em] text-[#ff3b30]">
                  <span className="h-[1px] w-7 bg-[#ff3b30]" />
                  <span>{storyClearedCount}/{totalStoryChapters} CHAPTERS · {ghostCount} GHOST</span>
                </div>
                <h1 className="mt-2 font-display text-6xl font-extrabold uppercase leading-[0.88] tracking-[0.04em] text-[#f2efe9] sm:text-7xl">
                  BLACK<br />
                  <span className="text-[#ff3b30]">CONTRACT</span>
                </h1>

                {/* Visual Loadout Strip: Suit Swatches + Active Weapon Silhouette + Car */}
                <div className="mt-4 flex flex-wrap items-center gap-3 border border-white/10 bg-[#0b0d13]/85 px-3 py-2">
                  <img
                    src={characterPreview("business")}
                    alt="Julian Voss"
                    className="h-9 w-9 shrink-0 border border-[#ff3b30]/50 object-cover object-top"
                  />
                  <div className="flex h-6 w-6 shrink-0 overflow-hidden border border-white/20">
                    <div className="h-full w-3" style={{ backgroundColor: activeSuit.suitColor }} />
                    <div className="h-full w-1.5" style={{ backgroundColor: activeSuit.tieColor }} />
                    <div className="h-full flex-1" style={{ backgroundColor: activeSuit.gloveColor }} />
                  </div>
                  <div className="h-6 w-[1px] bg-white/10" />
                  <div className="flex items-center gap-2 text-[#e5a93c]">
                    <WeaponOutlineSvg weaponId={activeWeaponSpec.id} className="h-6 w-20" />
                    <span className="font-mono text-[10px] font-bold uppercase">{activeWeaponSpec.shortName}</span>
                  </div>
                  <div className="h-6 w-[1px] bg-white/10" />
                  <div className="flex items-center gap-1.5 text-[#38bdf8]">
                    <Car className="size-3.5" />
                    <span className="font-mono text-[10px] font-bold uppercase">
                      {CARS.find((c) => c.id === save.selectedCar)?.name ?? "Golf"}
                    </span>
                  </div>
                </div>
              </div>

              {/* Primary Asymmetric 2-Card Action Grid */}
              <div className="grid grid-cols-1 gap-3 sm:grid-cols-12">
                <button
                  onClick={() => {
                    setSelectedChapterNum(nextStoryChapter.chapter);
                    if (nextStoryChapter.missionId !== undefined) {
                      setSelectedMissionId(nextStoryChapter.missionId);
                    }
                    setScreen("missions");
                  }}
                  data-augmented-ui="tl-clip br-clip border inlay"
                  className="voss-panel-signal group flex cursor-pointer flex-col justify-between p-4 text-left transition hover:brightness-125 sm:col-span-7"
                >
                  <div className="flex items-center justify-between gap-2">
                    <div className="flex items-center gap-2">
                      <span
                        className="flex size-7 items-center justify-center rounded-full font-display text-sm font-black text-[#07090e]"
                        style={{ background: nextStoryChapter.accent }}
                      >
                        {getMissionLetter(nextStoryChapter.missionId ?? -1, nextStoryChapter.surveillanceId)}
                      </span>
                      <span className="font-mono text-[10px] font-bold uppercase tracking-[0.22em] text-[#ff3b30]">
                        CH {nextStoryChapter.code}
                      </span>
                    </div>
                    <span className="inline-flex items-center gap-1 bg-[#ff3b30] px-1.5 py-0.5 font-mono text-[9px] font-black uppercase tracking-wider text-[#07080b]">
                      BRIEFING
                      <ArrowUpRight className="size-3 transition-transform group-hover:translate-x-0.5 group-hover:-translate-y-0.5" />
                    </span>
                  </div>
                  <div className="mt-3">
                    <div className="font-display text-3xl font-extrabold uppercase leading-none tracking-wide text-[#f2efe9]">
                      {nextStoryChapter.codename}
                    </div>
                    <div className="mt-1 font-mono text-[10px] uppercase tracking-wider text-[#9ea4b0]">
                      {nextStoryChapter.location}
                    </div>
                  </div>
                </button>

                <button
                  onClick={() => onStartMission(OPEN_WORLD_MISSION)}
                  data-augmented-ui="tr-clip bl-clip border inlay"
                  className="voss-panel-sharp group flex cursor-pointer flex-col justify-between p-4 text-left transition hover:border-[#38bdf8] sm:col-span-5"
                >
                  <div className="flex items-center justify-between">
                    <span className="font-mono text-[10px] font-bold uppercase tracking-[0.22em] text-[#38bdf8]">
                      OPEN WORLD
                    </span>
                    <Compass className="size-4 text-[#38bdf8]" />
                  </div>
                  <div className="mt-3">
                    <div className="font-display text-2xl font-extrabold uppercase leading-none tracking-wide text-[#f2efe9]">
                      WESTGATE
                    </div>
                    <div className="mt-1 font-mono text-[10px] uppercase tracking-wider text-[#8a909e]">
                      Drive · Missions · 9 Cars
                    </div>
                  </div>
                </button>
              </div>

              {/* Crisp Quick-Access Architectural Rail */}
              <div className="grid grid-cols-2 gap-2 sm:grid-cols-4">
                <button
                  onClick={() => setScreen("customize")}
                  className="flex cursor-pointer items-center gap-2.5 border border-white/12 bg-[#0d1016]/85 p-2.5 text-left transition hover:border-[#ff3b30]/70"
                >
                  <img
                    src={characterPreview("business")}
                    alt="Julian Voss"
                    className="h-9 w-9 shrink-0 border border-white/15 object-cover object-top"
                  />
                  <div className="min-w-0">
                    <div className="font-mono text-[9px] uppercase tracking-[0.18em] text-[#8a909e]">SUIT</div>
                    <div className="truncate font-display text-sm font-bold uppercase tracking-wide text-[#f2efe9]">
                      {activeSuit.name}
                    </div>
                  </div>
                </button>

                <button
                  onClick={() => setScreen("upgrades")}
                  className="flex cursor-pointer flex-col justify-center border border-white/12 bg-[#0d1016]/85 p-2.5 text-left transition hover:border-[#e5a93c]/70"
                >
                  <div className="flex items-center justify-between font-mono text-[9px] uppercase tracking-[0.18em] text-[#8a909e]">
                    <span>ARMORY</span>
                    {affordableCount > 0 && (
                      <span className="text-[#2dd4bf]">{affordableCount} RDY</span>
                    )}
                  </div>
                  <div className="mt-0.5 flex items-center justify-between gap-1 text-[#e5a93c]">
                    <WeaponOutlineSvg weaponId={activeWeaponSpec.id} className="h-5 w-16" />
                    <span className="truncate font-display text-xs font-bold uppercase">{activeWeaponSpec.shortName}</span>
                  </div>
                </button>

                <button
                  onClick={() => setScreen("garage")}
                  className="flex cursor-pointer flex-col justify-center border border-white/12 bg-[#0d1016]/85 p-2.5 text-left transition hover:border-[#38bdf8]/70"
                >
                  <div className="font-mono text-[9px] uppercase tracking-[0.18em] text-[#8a909e]">MOTORPOOL</div>
                  <div className="truncate font-display text-sm font-bold uppercase tracking-wide text-[#38bdf8]">
                    {CARS.find((c) => c.id === save.selectedCar)?.name ?? "Golf"}
                  </div>
                </button>

                <button
                  onClick={() => onStartMission(MISSIONS[0])}
                  className="flex cursor-pointer flex-col justify-center border border-white/12 bg-[#0d1016]/85 p-2.5 text-left transition hover:border-white/45"
                >
                  <div className="font-mono text-[9px] uppercase tracking-[0.18em] text-[#8a909e]">RANGE</div>
                  <div className="truncate font-display text-sm font-bold uppercase tracking-wide text-[#f2efe9]">
                    Calibration
                  </div>
                </button>
              </div>

              {/* Operative Readiness Telemetry Strip */}
              <div className="flex flex-wrap items-center gap-x-6 gap-y-2 border-t border-white/10 pt-3 font-mono text-[11px]">
                <div>
                  <span className="text-[#8a909e]">ARMOUR </span>
                  <span className="font-bold text-[#2dd4bf]">{stats.maxHp} HP</span>
                </div>
                <div>
                  <span className="text-[#8a909e]">STEP NOISE </span>
                  <span className="font-bold text-[#38bdf8]">{Math.round(stats.footstepNoiseMult * 100)}%</span>
                </div>
                <div>
                  <span className="text-[#8a909e]">SUPPRESSED </span>
                  <span className="font-bold text-[#e5a93c]">2.5× AMBUSH</span>
                </div>
                <button
                  onClick={() => setScreen("controls")}
                  className="ml-auto cursor-pointer text-[10px] uppercase tracking-[0.2em] text-[#8a909e] underline underline-offset-4 hover:text-[#f2efe9]"
                >
                  Field Manual
                </button>
              </div>
            </div>

            {/* Right-side 3D Operator Stage Telemetry */}
            <div className="pointer-events-none hidden self-end pb-2 text-right lg:block">
              <div className="font-mono text-[9px] uppercase tracking-[0.32em] text-[#ff3b30]">
                LIVE OPERATIVE FEED // DRAG TO ORBIT
              </div>
              <div className="mt-1 font-display text-2xl font-extrabold uppercase tracking-wider text-[#f2efe9]/90">
                Julian Voss · {activeSuit.name}
              </div>
            </div>
          </div>
        </div>
      )}

      {/* ================= SCREEN: MISSIONS / STORYLINE CAMPAIGN ================= */}
      {screen === "missions" && (
        <div className="pointer-events-auto relative z-10 mx-auto grid w-full max-w-6xl flex-1 grid-cols-1 gap-5 overflow-y-auto px-6 py-4 lg:grid-cols-12 lg:px-10">
          {/* Left: Chronological Storyline Roster (00–09) */}
          <div className="space-y-1.5 lg:col-span-5">
            <div className="mb-2 flex items-center justify-between font-mono text-[10px] font-bold uppercase tracking-[0.26em] text-[#8a909e]">
              <span>SOVEREIGN LEDGER</span>
              <div className="flex items-center gap-2">
                <button
                  type="button"
                  onClick={onOpenEvidenceWall}
                  className="inline-flex cursor-pointer items-center gap-1 border border-rose-500/35 bg-rose-500/10 px-2 py-0.5 text-[9px] text-rose-200 transition hover:border-rose-400 hover:bg-rose-500/20"
                >
                  <Crosshair className="size-3 text-rose-400" /> Evidence Wall
                </button>
                <button
                  type="button"
                  onClick={() => setReplayingPrologue(true)}
                  className="inline-flex cursor-pointer items-center gap-1 border border-white/15 bg-white/[0.04] px-2 py-0.5 text-[9px] text-[#cbd5e1] transition hover:border-[#ff3b30]/60 hover:text-white"
                >
                  <Volume2 className="size-3 text-[#ff3b30]" /> Cold Open
                </button>
                <span>{storyClearedCount}/{totalStoryChapters}</span>
              </div>
            </div>
            {STORYLINE_CHAPTERS.map((ch, idx) => {
              const prevAct = idx > 0 ? STORYLINE_CHAPTERS[idx - 1].act : null;
              const showActHeader = ch.act !== prevAct;
              const locked = !isStoryChapterUnlocked(ch, save);
              const active = selectedChapter.chapter === ch.chapter;
              const isSurv = ch.kind === "surveillance" && ch.surveillanceId;
              const missionRec = ch.missionId !== undefined ? save.records[ch.missionId] : undefined;
              const survRec = isSurv && ch.surveillanceId ? save.surveillanceRecords?.[ch.surveillanceId] : undefined;
              const completed = isStoryChapterCompleted(ch, save);
              const ghost = Boolean(missionRec?.ghost || survRec?.unseen);
              return (
                <div key={ch.chapter} className="space-y-1">
                  {showActHeader && (
                    <div className="pt-1.5 font-mono text-[9px] font-bold uppercase tracking-[0.28em] text-[#ff3b30]/85">
                      {ch.act}
                    </div>
                  )}
                  <button
                    disabled={locked}
                    onClick={() => {
                      setSelectedChapterNum(ch.chapter);
                      if (ch.missionId !== undefined) setSelectedMissionId(ch.missionId);
                    }}
                    className={`relative flex w-full cursor-pointer items-center justify-between border px-4 py-2 text-left transition disabled:cursor-not-allowed disabled:opacity-35 ${
                      active
                        ? "border-white/30 bg-white/[0.08]"
                        : "border-white/10 bg-[#0c0e14]/80 hover:border-white/25 hover:bg-white/[0.04]"
                    }`}
                  >
                    <div
                      className="absolute inset-y-0 left-0 w-1"
                      style={{ background: locked ? "#333" : active ? ch.accent : "transparent" }}
                    />
                    <div className="flex items-center gap-3 pl-1">
                      <span
                        className="flex size-7 shrink-0 items-center justify-center rounded-full font-display text-sm font-black text-[#07090e]"
                        style={{ background: locked ? "#334155" : ch.accent }}
                      >
                        {getMissionLetter(ch.missionId ?? -1, ch.surveillanceId)}
                      </span>
                      <div>
                        <div className="flex items-center gap-2">
                          <span className="font-display text-base font-extrabold uppercase leading-none tracking-wide text-[#f2efe9]">
                            {ch.codename}
                          </span>
                          {isSurv && (
                            <span className="border border-[#f59e0b]/45 bg-[#f59e0b]/15 px-1 py-0.5 font-mono text-[8px] font-bold uppercase tracking-wider text-[#f59e0b]">
                              HIT
                            </span>
                          )}
                        </div>
                        <div className="mt-1 font-mono text-[10px] uppercase tracking-wider text-[#8a909e]">
                          {ch.location}
                        </div>
                      </div>
                    </div>
                    <div className="flex flex-col items-end gap-1 font-mono text-[9px] uppercase tracking-widest">
                      <span className="text-[#8a909e]">{ch.timeOfDay}</span>
                      {locked ? (
                        <span className="inline-flex items-center gap-1 text-[#8a909e]">
                          <Lock className="size-3" /> LOCKED
                        </span>
                      ) : ghost ? (
                        <span className="border border-[#38bdf8]/50 bg-[#38bdf8]/15 px-1.5 py-0.5 text-[#38bdf8]">
                          GHOST
                        </span>
                      ) : completed ? (
                        <span className="border border-[#2dd4bf]/50 bg-[#2dd4bf]/15 px-1.5 py-0.5 text-[#2dd4bf]">
                          CLEARED
                        </span>
                      ) : null}
                    </div>
                  </button>
                </div>
              );
            })}
          </div>

          {/* Right: Chamfered Dossier Sheet */}
          <div className="lg:col-span-7">
            {activeSurvContract ? (
              <DossierShell tone="signal" className="flex h-full flex-col justify-between">
                <div className="space-y-4">
                  <div className="flex flex-wrap items-center justify-between gap-4 border-b border-white/10 pb-3.5">
                    <div className="flex items-center gap-4">
                      <img
                        src={characterPreview("civilian")}
                        alt={activeSurvContract.targetName}
                        className="h-16 w-16 shrink-0 border-2 border-[#f59e0b]/70 object-cover object-top"
                      />
                      <div>
                        <div className="flex items-center gap-2 font-mono text-[10px] font-bold uppercase tracking-[0.26em] text-[#f59e0b]">
                          <span className="flex size-5 items-center justify-center rounded-full bg-[#f59e0b] font-display text-xs font-black text-[#07090e]">
                            H
                          </span>
                          <span>CH {selectedChapter.code} // SURVEILLANCE</span>
                        </div>
                        <h2 className="mt-1 font-display text-4xl font-extrabold uppercase leading-none tracking-wide text-[#f2efe9]">
                          {activeSurvContract.targetName}
                        </h2>
                        <div className="mt-1 font-mono text-[10px] uppercase tracking-wider text-[#e5a93c]">
                          {activeSurvContract.targetRoleTitle} · {activeSurvContract.vehicle.label}
                        </div>
                      </div>
                    </div>
                  </div>

                  {/* Visual 3-Stage Hit Pipeline */}
                  <div className="grid grid-cols-3 gap-2">
                    <div className="border border-white/10 bg-black/35 p-3 text-center">
                      <EyeOff className="mx-auto size-5 text-[#f59e0b]" />
                      <div className="mt-1.5 font-display text-sm font-bold uppercase text-[#f2efe9]">01 · TAIL</div>
                      <div className="font-mono text-[9px] uppercase text-[#8a909e]">
                        {activeSurvContract.schedule.length} PHASES
                      </div>
                    </div>
                    <div className="border border-white/10 bg-black/35 p-3 text-center">
                      <Crosshair className="mx-auto size-5 text-[#ff3b30]" />
                      <div className="mt-1.5 font-display text-sm font-bold uppercase text-[#f2efe9]">02 · STRIKE</div>
                      <div className="font-mono text-[9px] uppercase text-[#8a909e]">
                        {activeSurvContract.schedule.filter((s) => s.isolatedWindow).length} WINDOWS
                      </div>
                    </div>
                    <div className="border border-white/10 bg-black/35 p-3 text-center">
                      <Compass className="mx-auto size-5 text-[#38bdf8]" />
                      <div className="mt-1.5 font-display text-sm font-bold uppercase text-[#f2efe9]">03 · DUMP</div>
                      <div className="font-mono text-[9px] uppercase text-[#8a909e]">DEEP PACIFIC</div>
                    </div>
                  </div>

                  <div className="grid grid-cols-2 gap-3 font-mono text-[10px] uppercase">
                    <div className="border border-white/10 bg-black/35 p-3">
                      <div className="text-[#8a909e]">RESIDENCE</div>
                      <div className="mt-1 font-bold text-[#f2efe9]">{activeSurvContract.residence.address}</div>
                    </div>
                    <div className="border border-white/10 bg-black/35 p-3">
                      <div className="text-[#8a909e]">WORKPLACE</div>
                      <div className="mt-1 font-bold text-[#f2efe9]">{activeSurvContract.workplace.name}</div>
                    </div>
                  </div>

                  <div className="grid grid-cols-3 gap-2 border border-white/10 bg-black/35 p-3 font-mono text-xs">
                    <div>
                      <div className="text-[9px] text-[#8a909e]">BASE</div>
                      <div className="font-bold text-[#e5a93c]">+{activeSurvContract.rewardBase} CR</div>
                    </div>
                    <div>
                      <div className="text-[9px] text-[#8a909e]">UNSEEN</div>
                      <div className="font-bold text-[#38bdf8]">+{activeSurvContract.unseenBonus} CR</div>
                    </div>
                    <div>
                      <div className="text-[9px] text-[#8a909e]">OCEAN DUMP</div>
                      <div className="font-bold text-[#2dd4bf]">+{activeSurvContract.deepSeaBonus} CR</div>
                    </div>
                  </div>
                </div>

                <div className="mt-4 flex items-center justify-end gap-4 border-t border-white/10 pt-3.5">
                  <TacticalButton tone="signal" onClick={() => onStartStoryChapter(selectedChapter)}>
                    Deploy Hit
                    <ArrowUpRight className="size-4" />
                  </TacticalButton>
                </div>
              </DossierShell>
            ) : (
              <DossierShell tone="signal" className="flex h-full flex-col justify-between">
                <div className="space-y-4">
                  <div className="flex flex-wrap items-center justify-between gap-4 border-b border-white/10 pb-3.5">
                    <div className="flex items-center gap-4">
                      <img
                        src={characterPreview(
                          activeMissionDef.id === 0
                            ? "business"
                            : activeMissionDef.id >= 5
                              ? "military"
                              : "security",
                        )}
                        alt={activeMissionDef.codename}
                        className="h-16 w-16 shrink-0 border-2 object-cover object-top"
                        style={{ borderColor: activeMissionDef.accent }}
                      />
                      <div>
                        <div
                          className="flex items-center gap-2 font-mono text-[10px] font-bold uppercase tracking-[0.26em]"
                          style={{ color: activeMissionDef.accent }}
                        >
                          <span
                            className="flex size-5 items-center justify-center rounded-full font-display text-xs font-black text-[#07090e]"
                            style={{ background: activeMissionDef.accent }}
                          >
                            {getMissionLetter(activeMissionDef.id)}
                          </span>
                          <span>CH {selectedChapter.code} // {activeMissionDef.codename}</span>
                        </div>
                        <h2 className="mt-1 font-display text-4xl font-extrabold uppercase leading-none tracking-wide text-[#f2efe9]">
                          {activeMissionDef.name}
                        </h2>
                      </div>
                    </div>
                  </div>

                  {/* Compact Visual Stats Bar */}
                  <div className="grid grid-cols-3 gap-2 font-mono text-[10px] uppercase">
                    <div className="border border-white/10 bg-black/35 p-2.5">
                      <div className="text-[#8a909e]">SECTOR</div>
                      <div className="mt-0.5 truncate font-bold text-[#f2efe9]">{activeMissionDef.location}</div>
                    </div>
                    <div className="border border-white/10 bg-black/35 p-2.5">
                      <div className="text-[#8a909e]">HOSTILES</div>
                      <div className="mt-0.5 font-bold text-[#ff3b30]">
                        {activeMissionDef.enemies.filter((e) => !e.boss).length} ARMED
                      </div>
                      <div className="mt-0.5 font-mono text-[9px] text-[#8a909e]">
                        {(() => {
                          const roster = activeMissionDef.enemies.filter((e) => !e.boss).length;
                          if (roster === 0) return "RANGE · NO HOSTILES";
                          const net = activeMissionDef.objectives.some((o) => o.kind === "destroy");
                          return `UP TO +${reinforcementBudget(roster)} REINFORCEMENTS${net ? " · CUT THE COMMS NET" : ""}`;
                        })()}
                      </div>
                    </div>
                    <div className="border border-white/10 bg-black/35 p-2.5">
                      <div className="text-[#8a909e]">WINDOW</div>
                      <div className="mt-0.5 font-bold text-[#38bdf8]">{activeMissionDef.timeOfDay}</div>
                    </div>
                  </div>

                  {(() => {
                    const c = getMissionConsequences(save, activeMissionDef.id);
                    if (!c.bannerTitle) return null;
                    return (
                      <div
                        className={`flex items-center gap-2.5 border px-3 py-2 font-mono text-[10px] uppercase ${
                          c.bannerTone === "advantage"
                            ? "border-[#2dd4bf]/40 bg-[#2dd4bf]/10 text-[#2dd4bf]"
                            : "border-[#f59e0b]/45 bg-[#f59e0b]/10 text-[#fbbf24]"
                        }`}
                      >
                        <Shield className="size-4 shrink-0" />
                        <span className="font-bold">{c.bannerTitle}</span>
                      </div>
                    );
                  })()}

                  <div className="grid grid-cols-1 gap-4 sm:grid-cols-2">
                    <div className="border border-white/10 bg-black/35 p-3.5">
                      <div className="mb-2 font-mono text-[10px] font-bold uppercase tracking-[0.26em] text-[#8a909e]">
                        OBJECTIVES
                      </div>
                      <ol className="space-y-2">
                        {activeMissionDef.objectives.map((o, i) => (
                          <li key={o.id} className="flex items-start gap-2 text-xs text-[#f2efe9]">
                            <span className="mt-px flex h-4 w-4 shrink-0 items-center justify-center border border-[#ff3b30]/55 bg-[#ff3b30]/10 font-mono text-[9px] font-bold text-[#ff8a80]">
                              {i + 1}
                            </span>
                            <span className="min-w-0 flex-1">
                              <span className="flex items-center gap-2">
                                <Target className="size-3 shrink-0 text-[#ff3b30]" />
                                <span className="leading-snug">{o.label}</span>
                                {o.count !== undefined && (
                                  <span className="ml-auto shrink-0 font-mono text-[10px] text-[#8a909e]">×{o.count}</span>
                                )}
                              </span>
                              {activeMissionDef.hints?.[o.id] && (
                                <span className="mt-0.5 block pl-5 font-mono text-[9px] leading-snug text-[#8a909e]">
                                  {activeMissionDef.hints[o.id]}
                                </span>
                              )}
                            </span>
                          </li>
                        ))}
                      </ol>
                    </div>

                    <div className="border border-white/10 bg-black/35 p-4 space-y-3">
                      <div className="font-mono text-[10px] font-bold uppercase tracking-[0.26em] text-[#8a909e]">
                        THREAT TIER &amp; CONTRACT PAYOUT
                      </div>
                      <div className="grid grid-cols-3 gap-1.5">
                        {(["operative", "veteran", "shadow"] as DifficultyMode[]).map((mode) => {
                          const prof = DIFFICULTY_PROFILES[mode];
                          const active = (save.difficulty ?? "operative") === mode;
                          return (
                            <button
                              key={mode}
                              type="button"
                              onClick={() => onSetDifficulty(mode)}
                              title={prof.subtitle}
                              className={`cursor-pointer border px-2 py-1.5 text-left transition ${
                                active
                                  ? mode === "shadow"
                                    ? "border-[#ff3b30] bg-[#ff3b30]/18 text-[#f2efe9]"
                                    : mode === "veteran"
                                      ? "border-[#e5a93c] bg-[#e5a93c]/18 text-[#f2efe9]"
                                      : "border-[#2dd4bf] bg-[#2dd4bf]/15 text-[#f2efe9]"
                                  : "border-white/10 bg-black/40 text-[#8a909e] hover:text-[#f2efe9]"
                              }`}
                            >
                              <div className="font-mono text-[10px] font-bold uppercase tracking-wider">
                                {prof.label}
                              </div>
                              <div className="font-mono text-[9px] opacity-80">{prof.rewardMult.toFixed(2).replace(/\.00$/, ".0")}× Cr</div>
                            </button>
                          );
                        })}
                      </div>
                      {(() => {
                        const diffMode: DifficultyMode = save.difficulty ?? "operative";
                        const r = previewMissionBaseReward(activeMissionDef.id, diffMode);
                        return (
                          <div className="space-y-2.5">
                            <div className="flex flex-wrap gap-4">
                              <CurrencyInline kind="credits" amount={r.credits} compact />
                              <CurrencyInline kind="intel" amount={r.intel} compact />
                              <CurrencyInline kind="salvage" amount={r.salvage} compact />
                            </div>
                            {activeMissionDef.id > 0 && (
                              <div className="border-t border-white/10 pt-2 font-mono text-[10px] text-[#38bdf8]">
                                GHOST BONUS (0 ALERTS): +120 CR · +35 INT · +20 SLV
                              </div>
                            )}
                          </div>
                        );
                      })()}
                    </div>
                  </div>
                </div>

                <div className="mt-4 flex items-center justify-end gap-4 border-t border-white/10 pt-3.5">
                  <TacticalButton tone="signal" onClick={() => onStartMission(activeMissionDef)}>
                    Deploy Operation
                    <ArrowUpRight className="size-4" />
                  </TacticalButton>
                </div>
              </DossierShell>
            )}
          </div>
        </div>
      )}

      {/* ================= SCREEN: UPGRADES / ARMORY ================= */}
      {screen === "upgrades" && (
        <div className="pointer-events-auto relative z-10 flex flex-1 overflow-hidden px-6 py-6 lg:px-10">
          <div className="flex w-full max-w-2xl flex-col gap-4 overflow-y-auto pr-2">
            {/* Silenced Weapon Selector */}
            <div data-augmented-ui="tr-clip bl-clip border inlay" className="voss-panel-sharp p-4">
              <div className="mb-2.5 flex items-center justify-between font-mono text-[10px] uppercase tracking-[0.24em]">
                <span className="text-[#8a909e]">ACTIVE PRIMARY // LIVE 3D PREVIEW</span>
                <span className="font-bold text-[#e5a93c]">{activeWeaponSpec.name}</span>
              </div>
              <div className="grid grid-cols-4 gap-2">
                {WEAPONS.map((w, idx) => {
                  const active = save.selectedWeapon === idx;
                  return (
                    <button
                      key={w.id}
                      onClick={() => onSelectWeapon(idx)}
                      className={`flex cursor-pointer flex-col items-start gap-1 border px-2.5 py-2 text-left transition ${
                        active
                          ? "border-[#ff3b30] bg-[#ff3b30]/15 text-[#f2efe9]"
                          : "border-white/10 bg-white/[0.03] text-[#8a909e] hover:border-white/30 hover:text-[#f2efe9]"
                      }`}
                    >
                      <div className="flex w-full items-center justify-between">
                        <span className="font-mono text-[9px] font-bold text-[#ff3b30]">0{w.slot}</span>
                        <span className="truncate font-display text-sm font-bold uppercase tracking-wide">
                          {w.shortName}
                        </span>
                      </div>
                      <WeaponOutlineSvg weaponId={w.id} className="h-7 w-full" />
                      <span className="flex w-full items-center justify-between font-mono text-[9px] tabular-nums">
                        <span className={idx === save.selectedWeapon ? "text-[#e5a93c]" : "text-[#6b7280]"}>
                          {carryKgFor(idx).toFixed(1)} kg
                        </span>
                        <span className="text-[#6b7280]">
                          {loadSpeedPenalty(carryKgFor(idx), false) > 0.005
                            ? `−${Math.round(loadSpeedPenalty(carryKgFor(idx), false) * 100)}% walk`
                            : "full pace"}
                        </span>
                      </span>
                    </button>
                  );
                })}
              </div>
            </div>

            {/* Armory Mode Toggle: Modular Gunsmith Bench vs Field Upgrades vs Body Stats */}
            <div className="grid grid-cols-3 gap-2">
              <TacticalButton
                shape="tab"
                tone={armoryMode === "bench" ? "signal" : "ghost"}
                onClick={() => {
                  setArmoryMode("bench");
                  onFocusWeaponBench(true);
                }}
                className="text-[11px]"
              >
                Gunsmith Bench
              </TacticalButton>
              <TacticalButton
                shape="tab"
                tone={armoryMode === "upgrades" ? "gold" : "ghost"}
                onClick={() => {
                  setArmoryMode("upgrades");
                  onFocusWeaponBench(false);
                }}
                className="text-[11px]"
              >
                Field Gear
              </TacticalButton>
              <TacticalButton
                shape="tab"
                tone={armoryMode === "body" ? "gold" : "ghost"}
                onClick={() => {
                  setArmoryMode("body");
                  onFocusWeaponBench(false);
                }}
                className="text-[11px]"
              >
                Body Stats
              </TacticalButton>
            </div>

            {armoryMode === "bench" && (
              <div className="space-y-3">
                {/* Live Tuning Telemetry Bar */}
                <div className="flex flex-wrap items-center justify-between gap-2 border border-white/12 bg-[#0c0e14]/90 px-4 py-2.5 font-mono text-[10px] uppercase">
                  <div className="flex flex-wrap items-center gap-3">
                    <span className="text-[#8a909e]">
                      MAG <b className="text-[#f2efe9]">{Math.round(activeWeaponSpec.magSize * stats.magMult * activeWeaponMods.magMult)}</b>
                    </span>
                    <span className="text-[#8a909e]">
                      RECOIL <b className="text-[#2dd4bf]">{Math.round(activeWeaponMods.recoilMult * 100)}%</b>
                    </span>
                    <span className="text-[#8a909e]">
                      SPREAD <b className="text-[#38bdf8]">{Math.round(activeWeaponMods.spreadMult * 100)}%</b>
                    </span>
                    <span className={activeWeaponMods.suppressed ? "text-[#2dd4bf]" : "text-[#e5a93c]"}>
                      {activeWeaponMods.suppressed ? "SUPPRESSED" : "LOUD BRAKE"}
                    </span>
                    <span className="text-[#8a909e]">
                      LOAD{" "}
                      <b className={activeCarryKg > 5 ? "text-[#fb923c]" : activeCarryKg > 3.2 ? "text-[#e5c07b]" : "text-[#f2efe9]"}>
                        {activeCarryKg.toFixed(1)}kg
                      </b>
                    </span>
                    <span className={activeSprintLoss > 0.12 ? "text-[#fb923c]" : "text-[#8a909e]"}>
                      MOBILITY{" "}
                      <b className="text-[#f2efe9]">
                        −{Math.round(activeSprintLoss * 100)}% run / −{Math.round(activeWalkLoss * 100)}% walk
                      </b>
                    </span>
                    <span className="text-[#8a909e]">
                      SWAY{" "}
                      <b className="text-[#f2efe9]">×{swayFactor(activeCarryKg).toFixed(1)}</b>
                    </span>
                  </div>
                  <div className="flex items-center gap-2">
                    <button
                      onClick={() => onFocusWeaponBench(true)}
                      className="cursor-pointer border border-[#38bdf8]/40 px-2 py-0.5 text-[9px] text-[#38bdf8] hover:bg-[#38bdf8]/15"
                    >
                      Zoom Gun
                    </button>
                    <button
                      onClick={() => onResetWeaponConfig(activeWeaponSpec.id)}
                      className="inline-flex cursor-pointer items-center gap-1 border border-white/15 px-2 py-0.5 text-[9px] text-[#8a909e] hover:text-[#f2efe9]"
                    >
                      <RotateCcw className="size-2.5" />
                      Default
                    </button>
                  </div>
                </div>

                {/* 4 Attachment Slots */}
                <div className="grid grid-cols-1 gap-3 sm:grid-cols-2">
                  {/* Optic */}
                  <div data-augmented-ui="br-clip border inlay" className="voss-panel p-3.5 space-y-2">
                    <div className="font-mono text-[10px] font-bold uppercase tracking-[0.22em] text-[#38bdf8]">
                      01 · OPTIC RAIL
                    </div>
                    <div className="grid grid-cols-2 gap-1.5">
                      {WEAPON_OPTIC_OPTS.map((o) => {
                        const on = activeWeaponCfg.optic === o.id;
                        return (
                          <button
                            key={o.id}
                            onClick={() => onUpdateWeaponConfig(activeWeaponSpec.id, { optic: o.id })}
                            title={o.note}
                            className={`cursor-pointer border px-2.5 py-1.5 text-left transition ${
                              on
                                ? "border-[#38bdf8] bg-[#38bdf8]/15 text-[#f2efe9]"
                                : "border-white/10 bg-white/[0.03] text-[#8a909e] hover:text-[#f2efe9]"
                            }`}
                          >
                            <div className="font-display text-xs font-bold uppercase">{o.label}</div>
                            <div className="truncate font-mono text-[9px] opacity-75">{o.note}</div>
                          </button>
                        );
                      })}
                    </div>
                  </div>

                  {/* Muzzle */}
                  <div data-augmented-ui="br-clip border inlay" className="voss-panel p-3.5 space-y-2">
                    <div className="font-mono text-[10px] font-bold uppercase tracking-[0.22em] text-[#e5a93c]">
                      02 · MUZZLE DEVICE
                    </div>
                    <div className="grid grid-cols-2 gap-1.5">
                      {WEAPON_MUZZLE_OPTS.map((m) => {
                        const on = activeWeaponCfg.muzzle === m.id;
                        return (
                          <button
                            key={m.id}
                            onClick={() => onUpdateWeaponConfig(activeWeaponSpec.id, { muzzle: m.id })}
                            title={m.note}
                            className={`cursor-pointer border px-2.5 py-1.5 text-left transition ${
                              on
                                ? "border-[#e5a93c] bg-[#e5a93c]/15 text-[#f2efe9]"
                                : "border-white/10 bg-white/[0.03] text-[#8a909e] hover:text-[#f2efe9]"
                            }`}
                          >
                            <div className="font-display text-xs font-bold uppercase">{m.label}</div>
                            <div className="truncate font-mono text-[9px] opacity-75">{m.note}</div>
                          </button>
                        );
                      })}
                    </div>
                  </div>

                  {/* Underbarrel */}
                  <div data-augmented-ui="br-clip border inlay" className="voss-panel p-3.5 space-y-2">
                    <div className="font-mono text-[10px] font-bold uppercase tracking-[0.22em] text-[#2dd4bf]">
                      03 · UNDERBARREL &amp; LASER
                    </div>
                    <div className="grid grid-cols-2 gap-1.5">
                      {WEAPON_UNDERBARREL_OPTS.map((u) => {
                        const on = activeWeaponCfg.underbarrel === u.id;
                        return (
                          <button
                            key={u.id}
                            onClick={() => onUpdateWeaponConfig(activeWeaponSpec.id, { underbarrel: u.id })}
                            title={u.note}
                            className={`cursor-pointer border px-2.5 py-1.5 text-left transition ${
                              on
                                ? "border-[#2dd4bf] bg-[#2dd4bf]/15 text-[#f2efe9]"
                                : "border-white/10 bg-white/[0.03] text-[#8a909e] hover:text-[#f2efe9]"
                            }`}
                          >
                            <div className="font-display text-xs font-bold uppercase">{u.label}</div>
                            <div className="truncate font-mono text-[9px] opacity-75">{u.note}</div>
                          </button>
                        );
                      })}
                    </div>
                  </div>

                  {/* Magazine */}
                  <div data-augmented-ui="br-clip border inlay" className="voss-panel p-3.5 space-y-2">
                    <div className="font-mono text-[10px] font-bold uppercase tracking-[0.22em] text-[#ff3b30]">
                      04 · MAGAZINE WELL
                    </div>
                    <div className="grid grid-cols-3 gap-1.5">
                      {WEAPON_MAG_OPTS.map((mg) => {
                        const on = activeWeaponCfg.magazine === mg.id;
                        return (
                          <button
                            key={mg.id}
                            onClick={() => onUpdateWeaponConfig(activeWeaponSpec.id, { magazine: mg.id })}
                            title={mg.note}
                            className={`cursor-pointer border px-2 py-1.5 text-left transition ${
                              on
                                ? "border-[#ff3b30] bg-[#ff3b30]/15 text-[#f2efe9]"
                                : "border-white/10 bg-white/[0.03] text-[#8a909e] hover:text-[#f2efe9]"
                            }`}
                          >
                            <div className="font-display text-xs font-bold uppercase">{mg.label}</div>
                            <div className="truncate font-mono text-[8px] opacity-75">{mg.note}</div>
                          </button>
                        );
                      })}
                    </div>
                  </div>
                </div>

                {/* Per-Part Coatings & Reticle Tint */}
                <div data-augmented-ui="tl-clip br-clip border inlay" className="voss-panel-sharp p-4 space-y-3">
                  <div className="font-mono text-[10px] font-bold uppercase tracking-[0.24em] text-[#8a909e]">
                    PER-PART CERAKOTE &amp; RETICLE FINISH ({DEFAULT_WEAPON_CONFIGS[activeWeaponSpec.id] ? activeWeaponSpec.shortName : ""})
                  </div>
                  {(
                    [
                      ["bodyFinish", "Receiver & Frame"],
                      ["accentFinish", "Stock & Handguard"],
                      ["hardwareFinish", "Rail & Hardware"],
                    ] as const
                  ).map(([field, label]) => (
                    <div key={field} className="flex flex-wrap items-center justify-between gap-2">
                      <span className="font-mono text-[10px] uppercase tracking-wider text-[#cfd4de]">{label}</span>
                      <div className="flex flex-wrap gap-1.5">
                        {WEAPON_PART_FINISHES.map((f) => {
                          const on = activeWeaponCfg[field] === f.id;
                          return (
                            <button
                              key={f.id}
                              onClick={() => onUpdateWeaponConfig(activeWeaponSpec.id, { [field]: f.id })}
                              title={f.name}
                              className={`flex cursor-pointer items-center gap-1.5 border px-2 py-1 text-[10px] transition ${
                                on
                                  ? "border-white bg-white/15 text-[#f2efe9]"
                                  : "border-white/12 bg-black/40 text-[#8a909e] hover:text-[#f2efe9]"
                              }`}
                            >
                              <span className="h-2.5 w-2.5 border border-white/30" style={{ background: f.swatch }} />
                              <span className="hidden sm:inline">{f.name}</span>
                            </button>
                          );
                        })}
                      </div>
                    </div>
                  ))}
                  <div className="flex items-center justify-between border-t border-white/10 pt-2.5">
                    <span className="font-mono text-[10px] uppercase tracking-wider text-[#cfd4de]">Optic / Laser Reticle</span>
                    <div className="flex gap-1.5">
                      {WEAPON_RETICLE_COLORS.map((rc) => {
                        const on = activeWeaponCfg.reticleColor.toLowerCase() === rc.hex.toLowerCase();
                        return (
                          <button
                            key={rc.hex}
                            onClick={() => onUpdateWeaponConfig(activeWeaponSpec.id, { reticleColor: rc.hex })}
                            title={rc.name}
                            className={`h-6 w-6 cursor-pointer border transition ${
                              on ? "scale-110 border-white" : "border-white/25 hover:scale-105"
                            }`}
                            style={{ background: rc.hex }}
                          />
                        );
                      })}
                    </div>
                  </div>
                </div>
              </div>
            )}

            {armoryMode === "upgrades" && (
              <>
                {/* Category Angled Vector Tabs */}
                <div className="flex flex-wrap gap-2">
                  {UPGRADE_TABS.map((t) => (
                    <TacticalButton
                      key={t.id}
                      shape="tab"
                      tone={upgradeTab === t.id ? "gold" : "ghost"}
                      onClick={() => setUpgradeTab(t.id)}
                      className="flex-1 text-[11px]"
                    >
                      {t.label}
                    </TacticalButton>
                  ))}
                </div>

                {/* Upgrade Rows */}
                <div className="space-y-2.5">
                  {UPGRADES.filter((u) => u.category === upgradeTab).map((u) => {
                    const lvl = getUpgradeLevel(save, u.id);
                    const maxed = lvl >= u.maxLevel;
                    const cost = maxed ? null : u.costs[lvl];
                    const affordable = cost ? canAfford(save.currencies, cost) : false;
                    return (
                      <div
                        key={u.id}
                        data-augmented-ui="br-clip border inlay"
                        className="voss-panel p-4"
                      >
                        <div className="flex items-start justify-between gap-4">
                          <div>
                            <div className="flex items-center gap-3">
                              <h3 className="font-display text-xl font-extrabold uppercase tracking-wide text-[#f2efe9]">
                                {u.name}
                              </h3>
                              <span className="font-mono text-[10px] font-bold text-[#e5a93c]">
                                TIER {lvl}/{u.maxLevel}
                              </span>
                            </div>
                            <p className="mt-0.5 text-xs text-[#8a909e]">{u.subtitle}</p>
                          </div>
                          <div className="flex gap-1 pt-1">
                            {Array.from({ length: u.maxLevel }).map((_, i) => (
                              <span
                                key={i}
                                className={`h-2 w-5 ${i < lvl ? "bg-[#ff3b30]" : "bg-white/12"}`}
                              />
                            ))}
                          </div>
                        </div>

                        <div className="mt-3 flex flex-wrap items-center justify-between gap-3 border-t border-white/10 pt-3">
                          <div className="flex items-center gap-2 font-mono text-[11px]">
                            <span className="text-[#8a909e]">
                              {lvl > 0 ? u.effectLabels[lvl - 1] : "BASE"}
                            </span>
                            {!maxed && (
                              <>
                                <span className="text-white/30">→</span>
                                <span className="font-bold text-[#2dd4bf]">{u.effectLabels[lvl]}</span>
                              </>
                            )}
                          </div>

                          {maxed ? (
                            <span className="border border-[#2dd4bf]/45 bg-[#2dd4bf]/10 px-3 py-1 font-mono text-[10px] font-bold uppercase tracking-widest text-[#2dd4bf]">
                              MAXED
                            </span>
                          ) : (
                            <div className="flex items-center gap-3">
                              <div className="flex items-center gap-3">
                                {(Object.entries(cost!) as [CurrencyKey, number][]).map(([k, v]) => (
                                  <CurrencyInline key={k} kind={k} amount={v} compact />
                                ))}
                              </div>
                              <TacticalButton
                                tone={affordable ? "gold" : "ghost"}
                                disabled={!affordable}
                                onClick={() => onBuyUpgrade(u.id)}
                                className="px-4 py-1.5 pb-2.5 text-[10px]"
                              >
                                Upgrade
                              </TacticalButton>
                            </div>
                          )}
                        </div>
                      </div>
                    );
                  })}
                </div>
              </>
            )}

            {armoryMode === "body" && (
              <div className="space-y-2.5">
                <div data-augmented-ui="tr-clip bl-clip border inlay" className="voss-panel p-4">
                  <div className="mb-1 flex items-center justify-between">
                    <span className="font-mono text-[10px] font-bold uppercase tracking-[0.22em] text-[#2dd4bf]">
                      PHYSICAL CONDITIONING // ORGANIC PROGRESSION
                    </span>
                    <span className="font-mono text-[10px] text-[#8a909e]">
                      LVL UP BY SPRINTING, CQC, SWIMMING & SHOOTING
                    </span>
                  </div>
                  <div className="mt-3 grid grid-cols-1 gap-2.5 sm:grid-cols-2">
                    {BODY_STAT_DEFS.map((def) => {
                      const val = bodyStats.values[def.id];
                      const xp = bodyStats.xp[def.id];
                      const need = xpForNextBodyLevel(val);
                      const xpPct = val >= 100 ? 100 : Math.min(100, Math.round((xp / Math.max(1, need)) * 100));
                      return (
                        <div key={def.id} className="border border-white/10 bg-black/35 p-3">
                          <div className="flex items-center justify-between">
                            <span className="font-display text-sm font-extrabold uppercase tracking-wide text-[#f2efe9]">
                              {def.name}
                            </span>
                            <span className="font-mono text-xs font-bold" style={{ color: def.accent }}>
                              {val}/100
                            </span>
                          </div>
                          <div className="mt-1.5 h-2 w-full bg-white/10">
                            <div
                              className="h-full transition-all duration-300"
                              style={{ width: `${val}%`, backgroundColor: def.accent }}
                            />
                          </div>
                          <div className="mt-1.5 flex items-center justify-between font-mono text-[10px]">
                            <span className="text-[#2dd4bf]">{def.bonusLabel(val)}</span>
                            <span className="text-white/45">{val >= 100 ? "MAXED" : `NEXT +1 · ${xpPct}%`}</span>
                          </div>
                          <div className="mt-1 font-mono text-[9px] text-[#8a909e]">{def.trainHint}</div>
                        </div>
                      );
                    })}
                  </div>
                </div>
              </div>
            )}
          </div>
        </div>
      )}

      {/* ================= SCREEN: TAILORED SUIT WARDROBE ================= */}
      {screen === "customize" && (
        <div className="pointer-events-auto relative z-10 flex flex-1 overflow-hidden px-6 py-6 lg:px-10">
          <div className="flex w-full max-w-2xl flex-col gap-4 overflow-y-auto pr-2">
            {/* Operative Identity Banner + Utility Actions */}
            <div className="flex flex-wrap items-center justify-between gap-3 border border-white/12 bg-[#0c0e14]/92 px-4 py-3">
              <div className="flex items-center gap-3">
                <img
                  src={characterPreview("business")}
                  alt="Julian Voss"
                  className="h-12 w-12 shrink-0 border border-[#ff3b30]/50 object-cover object-top"
                />
                <div>
                  <div className="font-mono text-[9px] uppercase tracking-[0.24em] text-[#ff3b30]">
                    JULIAN VOSS // TAILOR
                  </div>
                  <div className="font-display text-xl font-extrabold uppercase tracking-wide text-[#f2efe9]">
                    {activeSuit.name}
                  </div>
                </div>
              </div>
              <div className="flex items-center gap-2">
                <button
                  onClick={onRandomizeAppearance}
                  title="Randomize suit palette"
                  className="cursor-pointer border border-white/15 bg-white/[0.04] p-2 text-[#f2efe9] transition hover:border-[#ff3b30]"
                >
                  <Shuffle className="size-4" />
                </button>
                <button
                  onClick={() => onUpdateAppearance({ ...DEFAULT_APPEARANCE })}
                  title="Reset to Signature Noir"
                  className="cursor-pointer border border-white/15 bg-white/[0.04] p-2 text-[#8a909e] transition hover:text-[#f2efe9]"
                >
                  <RotateCcw className="size-4" />
                </button>
              </div>
            </div>

            {/* Active Selection Summary */}
            <div data-augmented-ui="tl-clip br-clip border inlay" className="voss-panel p-4">
              <div className="mb-3 flex items-center justify-between font-mono text-[10px] uppercase tracking-[0.24em]">
                <span className="text-[#8a909e]">READY-TO-WEAR SUIT PALETTES</span>
                <span className="text-[#f2efe9]">
                  EQUIPPED: <b className="text-[#ff3b30]">{activeSuit.name}</b>
                </span>
              </div>

              <div className="grid grid-cols-1 gap-2.5 sm:grid-cols-2">
                {SUIT_PRESETS.map((preset) => {
                  const selected = activeSuit.id === preset.id;
                  return (
                    <button
                      key={preset.id}
                      onClick={() => onUpdateAppearance({ suitPreset: preset.id })}
                      className={`group relative flex cursor-pointer items-center gap-3 border p-3 text-left transition ${
                        selected
                          ? "border-[#ff3b30] bg-[#ff3b30]/12"
                          : "border-white/10 bg-[#0d1016] hover:border-white/35"
                      }`}
                    >
                      {/* 4-Part Tailored Swatch Stack: Suit · Shirt · Tie · Leather Gloves */}
                      <div className="flex h-12 w-12 shrink-0 overflow-hidden border border-white/20 shadow-inner">
                        <div className="h-full w-5" style={{ backgroundColor: preset.suitColor }} title="Suit" />
                        <div className="h-full w-2.5" style={{ backgroundColor: preset.shirtColor }} title="Shirt" />
                        <div className="h-full w-2" style={{ backgroundColor: preset.tieColor }} title="Tie" />
                        <div className="h-full flex-1" style={{ backgroundColor: preset.gloveColor }} title="Gloves" />
                      </div>
                      <div className="min-w-0 flex-1">
                        <div className="flex items-center justify-between gap-2">
                          <span
                            className={`truncate font-display text-sm font-bold uppercase tracking-wide ${
                              selected ? "text-[#ff3b30]" : "text-[#f2efe9]"
                            }`}
                          >
                            {preset.name}
                          </span>
                          {selected && <Check className="size-3.5 shrink-0 text-[#ff3b30]" />}
                        </div>
                        <div className="mt-0.5 truncate text-[10px] text-[#cbd5e1]">{preset.subtitle}</div>
                        <div className="mt-0.5 truncate font-mono text-[9px] uppercase tracking-wider text-[#8a909e]">
                          {preset.gloveLabel}
                        </div>
                      </div>
                    </button>
                  );
                })}
              </div>
            </div>
          </div>
        </div>
      )}

      {/* ================= SCREEN: MOTORPOOL / DEALERSHIP (2-PANE SHOWROOM) ================= */}
      {screen === "garage" && (
        <div className="pointer-events-auto relative z-10 mx-auto grid w-full max-w-6xl flex-1 grid-cols-1 gap-6 overflow-y-auto px-6 py-6 lg:grid-cols-12 lg:px-10">
          {/* Left Roster */}
          <div className="space-y-1.5 lg:col-span-5">
            <div className="mb-3 flex items-center justify-between font-mono text-[10px] font-bold uppercase tracking-[0.28em] text-[#8a909e]">
              <span>WESTGATE MOTORPOOL</span>
              <span>{save.ownedCars.length}/{CARS.length} OWNED</span>
            </div>
            {CARS.map((car, idx) => {
              const owned = save.ownedCars.includes(car.id);
              const selected = garageCarId === car.id;
              const curbside = save.selectedCar === car.id;
              const paint = save.carPaints[car.id] ?? car.color;
              return (
                <button
                  key={car.id}
                  onClick={() => setGarageCarId(car.id)}
                  className={`relative flex w-full cursor-pointer items-center justify-between border px-4 py-2.5 text-left transition ${
                    selected
                      ? "border-[#38bdf8] bg-[#38bdf8]/10"
                      : "border-white/10 bg-[#0c0e14]/85 hover:border-white/30"
                  }`}
                >
                  <div className="flex items-center gap-3">
                    <span className="font-mono text-xs font-bold text-[#8a909e]">
                      0{idx + 1}
                    </span>
                    <span className="h-3.5 w-3.5 border border-white/30" style={{ background: paint }} />
                    <div>
                      <div className="font-display text-lg font-extrabold uppercase leading-none tracking-wide text-[#f2efe9]">
                        {car.name}
                      </div>
                      <div className="mt-0.5 font-mono text-[10px] uppercase tracking-wider text-[#8a909e]">
                        {car.maker} · {car.klass}
                      </div>
                    </div>
                  </div>
                  <div className="font-mono text-[10px] font-bold uppercase">
                    {curbside ? (
                      <span className="text-[#2dd4bf]">CURBSIDE</span>
                    ) : owned ? (
                      <span className="text-[#f2efe9]">OWNED</span>
                    ) : (
                      <span className="text-[#e5a93c]">{car.price} CR</span>
                    )}
                  </div>
                </button>
              );
            })}
          </div>

          {/* Right Spec Dossier */}
          <div className="lg:col-span-7">
            <DossierShell tone="ice" className="flex h-full flex-col justify-between">
              <div className="space-y-6">
                <div className="flex items-start justify-between gap-4 border-b border-white/10 pb-3">
                  <div>
                    <div className="font-mono text-[10px] font-bold uppercase tracking-[0.3em] text-[#38bdf8]">
                      {featuredCar.maker} // {featuredCar.klass}
                    </div>
                    <h2 className="mt-1 font-display text-4xl font-extrabold uppercase leading-none tracking-wide text-[#f2efe9]">
                      {featuredCar.name}
                    </h2>
                  </div>
                  <span
                    className="h-8 w-8 border border-white/30"
                    style={{ background: featuredPaint }}
                  />
                </div>

                {/* Live Interactive 3D Car Showroom Preview */}
                <CarPreview3D
                  carId={featuredCar.id}
                  paintHex={featuredPaint}
                  custom={featuredCustom}
                  label={`${featuredCar.maker} ${featuredCar.name}`}
                  className="h-64 w-full"
                />

                {/* Performance Gauges */}
                <div className="space-y-3 border border-white/10 bg-black/40 p-4 font-mono text-[11px] uppercase tracking-wider">
                  {(
                    [
                      ["TOP SPEED", featuredCar.stats.speed, "#38bdf8"],
                      ["HANDLING", featuredCar.stats.handling, "#e5a93c"],
                      ["ALL-WEATHER GRIP", featuredCar.stats.grip, "#2dd4bf"],
                    ] as [string, number, string][]
                  ).map(([label, val, col]) => (
                    <div key={label} className="flex items-center justify-between gap-4">
                      <span className="text-[#8a909e]">{label}</span>
                      <div className="flex gap-1.5">
                        {[1, 2, 3, 4, 5].map((n) => (
                          <span
                            key={n}
                            className="h-2.5 w-8"
                            style={{ background: n <= val ? col : "rgba(255,255,255,0.08)" }}
                          />
                        ))}
                      </div>
                    </div>
                  ))}
                </div>

                {/* Factory Paint Swatches */}
                {featuredOwned && (
                  <div>
                    <div className="mb-2 font-mono text-[10px] font-bold uppercase tracking-[0.24em] text-[#8a909e]">
                      FACTORY FINISH
                    </div>
                    <div className="flex flex-wrap gap-2">
                      {PAINT_COLORS.slice(0, 8).map((p) => {
                        const active = featuredPaint.toLowerCase() === p.hex.toLowerCase();
                        return (
                          <button
                            key={p.hex}
                            onClick={() => onSelectCar(featuredCar.id, p.hex)}
                            title={p.name}
                            className={`h-7 w-7 cursor-pointer border transition ${
                              active ? "scale-110 border-white" : "border-white/25 hover:scale-105"
                            }`}
                            style={{ background: p.hex }}
                          />
                        );
                      })}
                    </div>
                  </div>
                )}
              </div>

              <div className="mt-6 flex flex-wrap items-center justify-between gap-3 border-t border-white/10 pt-5">
                {featuredOwned ? (
                  <TacticalButton
                    tone={featuredActive ? "emerald" : "gold"}
                    onClick={() => onSelectCar(featuredCar.id)}
                  >
                    {featuredActive ? (
                      <>
                        <Check className="size-4" />
                        Selected Curbside
                      </>
                    ) : (
                      "Select Car"
                    )}
                  </TacticalButton>
                ) : (
                  <TacticalButton
                    tone={save.currencies.credits >= featuredCar.price ? "gold" : "ghost"}
                    disabled={save.currencies.credits < featuredCar.price}
                    onClick={() => onBuyCar(featuredCar.id)}
                  >
                    Buy · {featuredCar.price} Credits
                  </TacticalButton>
                )}

                <TacticalButton tone="ice" onClick={() => onStartMission(OPEN_WORLD_MISSION)}>
                  Drive in Westgate Bay
                  <ArrowUpRight className="size-4" />
                </TacticalButton>
              </div>
            </DossierShell>
          </div>
        </div>
      )}

      {/* ================= SCREEN: FIELD MANUAL & CONTROLS ================= */}
      {screen === "controls" && (
        <div className="pointer-events-auto relative z-10 mx-auto grid w-full max-w-5xl flex-1 grid-cols-1 gap-6 overflow-y-auto px-6 py-6 md:grid-cols-2 lg:px-10">
          <DossierShell tone="ghost">
            <div className="mb-4 font-mono text-[10px] font-bold uppercase tracking-[0.3em] text-[#ff3b30]">
              KEYBINDINGS MATRIX
            </div>
            <div className="space-y-2 text-xs">
              {KEYS.map(([k, v]) => (
                <div key={k} className="flex items-center justify-between border-b border-white/[0.06] pb-1.5">
                  <kbd className="border border-white/15 bg-white/[0.06] px-2 py-0.5 font-mono text-[10px] font-bold text-[#e5a93c]">
                    {k}
                  </kbd>
                  <span className="text-[#cfd4de]">{v}</span>
                </div>
              ))}
            </div>
          </DossierShell>

          <div className="flex flex-col justify-between gap-5">
            <DossierShell tone="ice">
              <div className="mb-4 font-mono text-[10px] font-bold uppercase tracking-[0.3em] text-[#38bdf8]">
                STEALTH PROTOCOLS
              </div>
              <div className="grid grid-cols-2 gap-3">
                <div className="border border-white/10 bg-black/40 p-3.5">
                  <Crosshair className="size-5 text-[#2dd4bf]" />
                  <div className="mt-2 font-display text-lg font-extrabold uppercase text-[#f2efe9]">2.5× AMBUSH</div>
                  <div className="font-mono text-[10px] uppercase text-[#8a909e]">SUPPRESSED · UNAWARE</div>
                </div>
                <div className="border border-white/10 bg-black/40 p-3.5">
                  <Footprints className="size-5 text-[#38bdf8]" />
                  <div className="mt-2 font-display text-lg font-extrabold uppercase text-[#f2efe9]">[C] SILENT</div>
                  <div className="font-mono text-[10px] uppercase text-[#8a909e]">0% FOOTSTEP NOISE</div>
                </div>
                <div className="border border-white/10 bg-black/40 p-3.5">
                  <Skull className="size-5 text-[#e5a93c]" />
                  <div className="mt-2 font-display text-lg font-extrabold uppercase text-[#f2efe9]">[V] / [F] STRIKE</div>
                  <div className="font-mono text-[10px] uppercase text-[#8a909e]">INSTANT TAKEDOWN</div>
                </div>
                <div className="border border-white/10 bg-black/40 p-3.5">
                  <Ghost className="size-5 text-[#ff3b30]" />
                  <div className="mt-2 font-display text-lg font-extrabold uppercase text-[#f2efe9]">0 ALERTS</div>
                  <div className="font-mono text-[10px] uppercase text-[#8a909e]">+120 CR GHOST BONUS</div>
                </div>
              </div>
            </DossierShell>

            <div className="flex flex-wrap items-center justify-between gap-3 border border-white/12 bg-[#0c0e14]/90 p-4">
              <TacticalButton tone="ice" onClick={onDownloadGlb} className="px-4 py-2 pb-2.5 text-[10px]">
                <Download className="size-3.5" />
                Download {selectedCharacter.name} Rig (GLB)
              </TacticalButton>
              <TacticalButton tone="signal" onClick={onResetSave} className="px-4 py-2 pb-2.5 text-[10px]">
                Reset Progress
              </TacticalButton>
            </div>
          </div>
        </div>
      )}

      {/* ================= NOIR COLD OPEN PROLOGUE (FIRST LAUNCH) ================= */}
      {showPrologue && (
        <div className="pointer-events-auto fixed inset-0 z-50 flex items-center justify-center bg-[#04060a]/95 p-6 backdrop-blur-md">
          <div className="w-full max-w-2xl border border-white/15 bg-[#090c12]/95 p-8 shadow-[0_32px_100px_rgba(0,0,0,0.92)]">
            <div className="flex items-center justify-between border-b border-white/10 pb-3 font-mono text-[10px] uppercase tracking-[0.28em] text-[#ff3b30]">
              <span>CASE FILE 00 // COLD OPEN</span>
              <span>WESTGATE BAY · 02:14 HRS</span>
            </div>

            <div className="mt-6 flex items-center gap-5">
              <img
                src={characterPreview("business")}
                alt="Julian Voss"
                className="h-20 w-20 shrink-0 border border-white/20 object-cover object-top"
              />
              <div>
                <div className="font-mono text-[10px] uppercase tracking-[0.24em] text-[#8a909e]">
                  JULIAN VOSS · VOICE LOG
                </div>
                <h2 className="mt-1 font-display text-3xl font-extrabold uppercase tracking-wide text-[#f2efe9]">
                  The Sovereign Ledger
                </h2>
              </div>
            </div>

            <blockquote className="mt-6 border-l-2 border-[#ff3b30] pl-4 font-sans text-base leading-relaxed text-[#dde2ec]">
              &ldquo;A crooked banker took my money. Three weeks later, Westgate called it a suicide.
              It wasn&apos;t. Someone wiped the ledger — and every name on it still breathes.&rdquo;
            </blockquote>

            <div className="mt-7 flex flex-wrap items-center justify-between gap-3 border-t border-white/10 pt-5">
              <button
                type="button"
                onClick={replayPrologueAudio}
                className="inline-flex cursor-pointer items-center gap-2 border border-white/20 bg-white/[0.04] px-4 py-2 font-mono text-xs font-bold uppercase tracking-wider text-[#cfd4de] transition hover:border-white/45 hover:text-white"
              >
                <Volume2 className={`size-4 ${prologuePlaying ? "text-[#38bdf8]" : ""}`} />
                {prologuePlaying ? "Playing Voss Log..." : "Play Voice Log"}
              </button>

              <div className="flex items-center gap-2.5">
                <button
                  type="button"
                  onClick={dismissPrologue}
                  className="cursor-pointer border border-white/15 bg-transparent px-4 py-2 font-mono text-xs uppercase tracking-wider text-[#8a909e] hover:text-white"
                >
                  Skip
                </button>
                <TacticalButton tone="signal" onClick={dismissPrologue}>
                  Enter Westgate
                  <ArrowUpRight className="size-4" />
                </TacticalButton>
              </div>
            </div>
          </div>
        </div>
      )}
    </div>
  );
}
