#include "westgate/NpcBehaviorAndDialogue.hpp"

#include <algorithm>
#include <array>

namespace westgate {
namespace {

uint32_t hashNpcSeed(uint32_t x) {
  x ^= x >> 16;
  x *= 0x7feb352du;
  x ^= x >> 15;
  x *= 0x846ca68bu;
  x ^= x >> 16;
  return x;
}

template <size_t N>
const char* pickFrom(const std::array<const char*, N>& arr, uint32_t h) {
  return arr[h % N];
}

// ---------------------------------------------------------------------------
// 1. Ambient Sidewalk & Social Banter (Westgate Bay Lore)
// ---------------------------------------------------------------------------
constexpr std::array<const char*, 18> kAmbientChatter = {
  "Rent in Sovereign Hills went up another twelve percent—who's even buying these places?",
  "Did you catch last night's Iron Pit card? Mensah folded that guy in forty seconds flat!",
  "My BAWSAQ portfolio is bleeding red again, should've shorted Harbor Logistics.",
  "Swear to God, Westgate drivers treat red lights like friendly suggestions.",
  "Just grabbed an iced espresso on Midtown Plaza—seven bucks! Robbery in broad daylight.",
  "They're saying some suit took down a whole mercenary crew down by Eastgate Quay.",
  "Traffic on Bayshore Bridge was backed up all the way to Mirror Park this morning.",
  "If my boss texts my PearPhone one more time on my lunch break, I'm tossing it in the bay.",
  "Ocean breeze feels amazing today, way better than breathing diesel by the docks.",
  "My cousin works valet downtown—says half those V10 exotics are bought with dirty cash.",
  "Ironworks Athletic Club is packed every evening now, everybody thinks they're a contender.",
  "Heard sirens screaming toward Legion Square at three AM again. Classic Westgate.",
  "Gotta pick up dry cleaning before six or my partner is locking me out tonight.",
  "Best fish tacos on the whole coast are right down by the west pier, trust me.",
  "WSPD had three cruisers parked outside the vault tower earlier—something big went down.",
  "Every time I wash my car, Westgate clouds roll in twenty minutes later.",
  "New PearOS update drained forty percent of my battery just walking four blocks.",
  "You ever notice nobody in a tailored suit in this city actually works in an office?",
};

constexpr std::array<const char*, 16> kSocialReplies = {
  "No way, seriously? Only in Westgate Bay, man.",
  "Tell me about it! I was literally saying the exact same thing yesterday.",
  "Haha, keep your voice down before half the block hears you!",
  "Hundred percent. Put twenty bucks on the underdog at the bookie and thank me later.",
  "Wait—for real? Show me the clip on your PearPhone!",
  "Man, I'd move up the coast tomorrow if the food here wasn't this good.",
  "Facts. Just keep your head on a swivel around Downtown after dark.",
  "You're brave saying that out loud on this avenue!",
  "Bro, don't even get me started on Harbor district landlords.",
  "Drinks on me Friday if that BAWSAQ call actually prints.",
  "Honestly? At this point nothing in this city surprises me anymore.",
  "Swear on everything! Saw it with my own two eyes.",
  "Give it a week, it'll be all over Cruiser Talk 98.4.",
  "Smart move. Stay out of the crossfire and stack paper.",
  "Hold up, text me the address—I gotta check that spot out.",
  "Yeah, yeah, you say that every single week!",
};

// ---------------------------------------------------------------------------
// 2. Proximity Greet (Walking Closely Past Player)
// ---------------------------------------------------------------------------
constexpr std::array<const char*, 8> kGreetFriendly = {
  "Morning! Beautiful day out in the Bay, huh?",
  "Hey there, how's it going, boss?",
  "What's good! Stay safe out on these streets.",
  "Good seeing a friendly face around here—take it easy!",
  "Afternoon! Enjoy the breeze while it lasts.",
  "Hey! Hope Westgate's treating you right today.",
  "Nodding back at ya—have a good one!",
  "Peace, friend! Watch the crosswalks up ahead.",
};
constexpr std::array<const char*, 8> kGreetTimid = {
  "O-oh, excuse me—just squeezing right past you!",
  "Hi... sorry, didn't mean to get in your way.",
  "Pardon me, sir, coming through on your right...",
  "Uh, hey... nice day, please don't mind me.",
  "Sorry! Sidewalk's super crowded today...",
  "Just heading home, keeping to myself...",
  "Oh! Startled me for a second there—hi.",
  "Let me step aside so you have plenty of room!",
};
constexpr std::array<const char*, 8> kGreetSarcastic = {
  "Look out everybody, main character walking through.",
  "Whole ten-foot sidewalk and you gotta hug my shoulder?",
  "Yeah, strut harder, buddy—maybe the concrete'll clap.",
  "Oh great, another guy in a suit who thinks he owns the zip code.",
  "Don't mind us regular taxpayers, your majesty.",
  "Walking like there's an explosion behind you in slow motion.",
  "Try breathing a little louder next time you pass me.",
  "Welcome to Westgate, where personal space goes to die.",
};
constexpr std::array<const char*, 8> kGreetHothead = {
  "Keep walking, pal—don't even look my way.",
  "Give me six feet unless you're looking to test your jaw.",
  "Watch the shoulders, slick. I'm not in the mood today.",
  "Step wide around me, suit.",
  "Eyes forward and keep those boots moving.",
  "You walking this close on purpose or you just dumb?",
  "Plenty of pavement over there—use it.",
  "Don't crowd me, bro. Seriously.",
};
constexpr std::array<const char*, 8> kGreetTough = {
  "Sup. Watch yourself down this block.",
  "Steady there, big dog.",
  "Keep it moving, we got no problem.",
  "Nod and walk—respect goes both ways round here.",
  "Easy on the corner, pal.",
  "Looking sharp, just keep the peace on my street.",
  "Stay sharp out here, city's restless today.",
  "All good, brother—mind your step.",
};
constexpr std::array<const char*, 8> kGreetNosy = {
  "Wait a second... aren't you that guy from the Legion Square rumor?!",
  "Ooh, somebody's walking like they've got serious business!",
  "Hold up, I swear I saw your silhouette on Bleeter last night!",
  "Where you headed in such a rush? Spill the tea!",
  "Looking mysterious as hell—what's the play today?",
  "I know a high-roller walk when I see one!",
  "Yo, check out the posture on this guy!",
  "Something big happens everywhere you walk, doesn't it?",
};

// ---------------------------------------------------------------------------
// 3. Personal Space Stare-Down (Standing Right in NPC's Face)
// ---------------------------------------------------------------------------
constexpr std::array<const char*, 6> kStareFriendly = {
  "Uh, hey... do I have coffee on my shirt or something?",
  "Can I help you find a street, friend? You're awfully close.",
  "Everything okay, pal? You're kinda staring right through me.",
  "Haha, okay, starting to feel a little awkward here...",
  "Did we go to school together or...? No? Okay then!",
  "Alright buddy, a little breathing room would be awesome.",
};
constexpr std::array<const char*, 6> kStareTimid = {
  "P-please stop looking at me like that, I don't have any cash!",
  "Okay you're freaking me out—I'm leaving right now!",
  "I didn't see anything, I swear! Leave me alone!",
  "Why are you standing so close?! Please back up!",
  "Nope, nope, I know how this ends—I'm outta here!",
  "Somebody help, this guy won't stop staring at me!",
};
constexpr std::array<const char*, 6> kStareSarcastic = {
  "Take a picture, pal, it'll last longer—my PearPhone does portrait mode.",
  "Are we about to kiss or did your brain just buffer?",
  "Blink twice if somebody unplugged your controller, weirdo.",
  "Yeah, stare harder, maybe you'll unlock telepathy.",
  "Do I charge rent by the minute for living in your eyeballs?",
  "Fascinating conversation. Truly a masterclass in awkward silence.",
};
constexpr std::array<const char*, 6> kStareHothead = {
  "You got a staring problem?! Back the hell up right now!",
  "Keep grilling my face for two more seconds and we're throwing hands!",
  "What?! Say it with your chest instead of staring at me!",
  "Last warning, suit—step out of my face or catch a two-piece!",
  "Oh, you sizing me up?! Stand right there and find out!",
  "Get out my grill before I rearrange yours!",
};
constexpr std::array<const char*, 6> kStareTough = {
  "Step back, partner. Don't mistake patience for weakness.",
  "You testing me? Take two steps back while we're still polite.",
  "I don't flinch, buddy. Move along before this turns ugly.",
  "Wrong guy to try intimidating on this block.",
  "Last chance to walk away with your teeth straight.",
  "Say what you want or clear my airspace.",
};
constexpr std::array<const char*, 6> kStareNosy = {
  "Ooh, intense eye contact! Are we having a standoff right now?!",
  "Wait, let me open my front camera—this tension is cinema!",
  "Why are you looking at me like a movie detective?!",
  "If you're recruiting for a heist, my schedule's wide open!",
  "Okay mysterious stranger, blink contest starts NOW!",
  "Chat, look at how close this dude is standing to me!",
};

// ---------------------------------------------------------------------------
// 4. Shoulder Bump / Sprinting Collision
// ---------------------------------------------------------------------------
constexpr std::array<const char*, 6> kBumpFriendly = {
  "Whoa! Easy there, friend—almost spilled my coffee!",
  "Oof! Watch your step, pal, no harm done!",
  "Hey, slow down! Sidewalk's not a racetrack!",
  "Careful, buddy! Nearly knocked the wind outta me!",
  "Whoa, fire drill?! Watch where you're sprinting!",
  "All good, just watch the corners next time!",
};
constexpr std::array<const char*, 6> kBumpTimid = {
  "Ow! I'm so sorry—please don't hit me, I'm running!",
  "Ahh! Don't hurt me! Getting out of your way right now!",
  "Oh god, sorry, sorry, my fault! Don't swing!",
  "Yikes! Take the whole sidewalk, I'm gone!",
  "Ow, my shoulder! Please, I don't want any trouble!",
  "Eep! Running away, don't mind me!",
};
constexpr std::array<const char*, 6> kBumpSarcastic = {
  "Oh pardon ME for existing in three dimensions, jerk!",
  "Ever heard of steering with your legs, genius?!",
  "Nice shoulder check—do they pay you to be a bowling ball?",
  "Yeah, don't say 'excuse me' or anything, caveman!",
  "Two perfectly good eyes and zero spatial awareness!",
  "Great, wrinkle my jacket AND walk off—classy!",
};
constexpr std::array<const char*, 7> kBumpHothead = {
  "OH HELL NO! You shoulder-check ME?! Put 'em up right now!",
  "Bump into me again—actually nah, we're settling this RIGHT HERE!",
  "Watch where you're walking, punk! Time to teach you some manners!",
  "You just picked a fight with the wrong Westgate local! Square up!",
  "Think you can shove past me?! Catch these hands, suit!",
  "That's it! Nobody checks my shoulder and walks away!",
  "Oh you wanted smoke?! Congratulations, you found the whole chimney!",
};
constexpr std::array<const char*, 6> kBumpTough = {
  "Watch that shoulder, pal—do that again and you're tasting concrete!",
  "Whoa, check yourself! Next shove gets answered with a right hook!",
  "Easy, champ. You bounced off me harder than I bounced off you.",
  "Careful who you barge into on Harbor time—want to test your chin?",
  "Try shoving through me again and we're clinching right here!",
  "Mind your weight, partner, or I'll plant you on the curb!",
};
constexpr std::array<const char*, 6> kBumpNosy = {
  "Hey! Almost cracked my PearPhone screen—do you know what this costs?!",
  "Whoa, aggressive sprint! Who's chasing you—cops or exes?!",
  "Ow! Watch the merchandise, I'm filming a vlog here!",
  "Yo, chill with the football tackle on a Tuesday!",
  "Bro nearly sent me into orbit! Where's the fire?!",
  "Hey! Ruined my shot AND scuffed my sneakers!",
};

// ---------------------------------------------------------------------------
// 5. aggressive Brawler Start-Fight, Mid-Combat Taunts & Retreat
// ---------------------------------------------------------------------------
constexpr std::array<const char*, 12> kBrawlerStartFight = {
  "Alright tough guy, fists up! Let's see what that fancy suit's hiding!",
  "You wanted my attention?! You got all of it—square up!",
  "Welcome to Westgate street rules, pal—no refs out here!",
  "I been itching to knock somebody out all morning! Come here!",
  "Keep that chin tucked, pretty boy, I swing heavy!",
  "Think you run this block?! Step into pocket range!",
  "Let's dance! I spar at Ironworks six nights a week!",
  "Hands up! Nobody disrespects me on my own avenue!",
  "I'm about to fold that tailored jacket with you still in it!",
  "Talk's over—time to test that jaw!",
  "Come get this work! Let's see your footwork!",
  "Wrong pedestrian, wrong day—catch this combo!",
};

constexpr std::array<const char*, 14> kBrawlerTaunts = {
  "Eat this right hook!",
  "Hands up! Too slow on the guard!",
  "Come on, swing back! Show me something!",
  "That all Iron Pit taught you?!",
  "Body, head—keep guessing, slick!",
  "Stand still so I can sleep you!",
  "You hit softer than the ocean breeze!",
  "Step in the pocket, stop backing up!",
  "Watch the uppercut—BOOM!",
  "Whole block's watching you get pieced up!",
  "Keep bobbing, I'll catch that chin eventually!",
  "Westgate street certified, baby!",
  "Ooh, felt that one rattle your ribs, huh?!",
  "Nobody saves you out on the pavement!",
};

constexpr std::array<const char*, 8> kBrawlerRetreat = {
  "Alright, alright, CHILL! You got hands, I'm out!",
  "Whoa—okay, point taken! My ribs are cooked, peace!",
  "Timeout, timeout! Dude hits like a freight train—run!",
  "Okay you're crazy, I'm not dying over sidewalk pride!",
  "Mercy! Keep the block, bro, I'm calling my dentist!",
  "Nah, this guy's an assassin—abort, abort!",
  "Uncle! Take the win, man, I'm sprinting home!",
  "My jaw! Nope, I'm done, enjoy your day boss!",
};

// ---------------------------------------------------------------------------
// 6. Weapon Aimed Directly at NPC vs Brandished on Street vs Gunfire Panic
// ---------------------------------------------------------------------------
constexpr std::array<const char*, 12> kWeaponAimedTerror = {
  "WOAH WOAH DON'T SHOOT! Hands are up, take whatever you want!",
  "Please! I got kids at home, point that thing somewhere else!",
  "Jesus Christ, don't pull the trigger! I didn't see your face, I swear!",
  "Easy, easy! Keep your finger off the trigger, I'm backing away!",
  "OH GOD HE'S POINTING A GUN AT ME! SOMEBODY HELP!",
  "Take my watch, take my PearPhone—just let me walk away alive!",
  "Don't shoot! Don't shoot! I'm nobody, man, please!",
  "I'm on the ground, don't kill me! Please!",
  "Whoa! Chill, chill, we got zero beef, put the iron down!",
  "No no no—not like this! Please lower the gun!",
  "Hands up! Look, empty pockets, let me live!",
  "Sweet mother of mercy, point that barrel away from my face!",
};

constexpr std::array<const char*, 6> kWeaponAimedDefiant = {
  "Pointing iron in broad daylight?! Better use it or put it away, coward!",
  "Oh, tough guy needs a piece to win an argument?!",
  "Shaking barrel, pal—you don't got the nerve!",
  "Pulling heat on unarmed locals? Real classy, tough guy!",
  "Go ahead, WSPD's two blocks away—make both our days!",
  "Big man behind a trigger! Put the gun down and fight fair!",
};

constexpr std::array<const char*, 10> kWeaponBrandished = {
  "Yo... that dude's walking around with a live firearm out!",
  "Everybody cross the street, he's openly carrying heavy iron!",
  "Keep your head down and walk faster—he's strapped!",
  "Uh, 911? Yeah there's an armed guy strolling down the sidewalk!",
  "Nope! Turning right back around, he's got a gun drawn!",
  "Did nobody else just see the suppressor on that piece?!",
  "Time to get indoors—nothing good happens when guns come out!",
  "Stay cool, don't make eye contact, he's holding a weapon...",
  "Man, Westgate open-carry laws did NOT cover assault rifles!",
  "Grab the kids and duck around the corner—he's armed!",
};

constexpr std::array<const char*, 14> kGunfirePanic = {
  "SHOTS FIRED! EVERYBODY GET DOWN!",
  "GUNFIRE! RUN FOR YOUR LIVES!",
  "ACTIVE SHOOTER ON THE AVENUE—SCATTER!",
  "OH MY GOD THEY'RE SHOOTING! DUCK BEHIND THE CARS!",
  "GET OFF THE STREET! BULLETS FLYING EVERYWHERE!",
  "CALL SWAT RIGHT NOW—IT'S A WARZONE OUT HERE!",
  "HEADS DOWN, HEADS DOWN! MOVE IT!",
  "HOLY SHIT—RUN! DON'T LOOK BACK!",
  "INTO THE ALLEY, GO GO GO!",
  "HE'S LETTING ROUNDS OFF! CLEAR THE BLOCK!",
  "MY EARS! GET BEHIND CONCRETE!",
  "NOPE, NOT CATCHING A STRAY TODAY—RUN!",
  "SCREW MY GROCERIES, I'M RUNNING!",
  "WSPD! SOMEBODY SEND UNITS IMMEDIATELY!",
};

// ---------------------------------------------------------------------------
// 7. Melee Brawl Witness & Pain Reactions
// ---------------------------------------------------------------------------
constexpr std::array<const char*, 8> kMeleeWitnessNosy = {
  "WORLDSTAR! Yo I got the whole street fight in 60 FPS!",
  "Ooh, did you hear that chin check?! Straight to Bleeter!",
  "Hold up, zoom in—suit guy knows real boxing!",
  "Chat, we got a live heavyweight scrap on the sidewalk!",
  "Don't step in front of my lens, he's winding up an uppercut!",
  "Yo somebody ring a bell, we got Iron Pit for free out here!",
  "Look at the footwork though! Going viral tonight!",
  "Keep swinging, my livestream viewers just doubled!",
};

constexpr std::array<const char*, 8> kMeleeWitnessGeneral = {
  "Whoa, street fight! Give 'em room or call the cops!",
  "Hey, break it up before somebody cracks their skull on the curb!",
  "Oh snap, they're throwing real haymakers out here!",
  "Get back! Those two are swinging for the fences!",
  "Somebody call security—he's dropping people on the sidewalk!",
  "Damn, clean combo... glad that wasn't my jaw!",
  "Nope, walking around this whole block!",
  "Watch out, fists flying right by the crosswalk!",
};

constexpr std::array<const char*, 10> kPainReactions = {
  "Argh! Son of a—my ribs!",
  "Ugh! Cheap shot, maniac!",
  "Ow! God—why?!",
  "Gah! Broke my damn nose!",
  "Ngh—somebody stop this psycho!",
  "Agh! What the hell is wrong with you?!",
  "Oof—knocked the air clean outta my lungs!",
  "Ow! Help! Police!",
  "Grrgh—lucky shot, bastard!",
  "Ahh! Please, stop!",
};

// ---------------------------------------------------------------------------
// 8. Driving Reactions: Near-Miss, Horn, Crash, Carjacking & Nice Ride
// ---------------------------------------------------------------------------
constexpr std::array<const char*, 12> kRecklessNearMiss = {
  "HEY! WATCH THE CROSSWALK, MANIAC!",
  "ARE YOU BLIND?! THIS IS A SIDEWALK, NOT AN EXPRESSWAY!",
  "WHO GAVE YOU A LICENSE—A CEREAL BOX?!",
  "HOLY—HE ALMOST CLIPPED MY KNEECAPS AT SIXTY!",
  "SLOW DOWN! PEOPLE ARE WALKING HERE, PSYCHO!",
  "YEAH KEEP DRIFTING, IDIOT—HOPE YOU WRAP IT AROUND A LAMPPOST!",
  "JESUS! MY LIFE JUST FLASHED BEFORE MY EYES!",
  "STAY BETWEEN THE LINES, LUNATIC!",
  "MY COFFEE! YOU NEARLY RAN ME FLAT!",
  "GET YOUR LICENSE REVOKED, RECKLESS CLOWN!",
  "JUMP BACK! HE'S DRIVING ON THE PAVEMENT!",
  "GOT YOUR PLATE NUMBER, MANIAC—CALLING HIGHWAY PATROL!",
};

constexpr std::array<const char*, 8> kHornFriendlyTimid = {
  "AHH! Jeez, you scared ten years off my life with that horn!",
  "Whoa—okay, okay, I'm out of the lane! Sorry!",
  "Yikes! Loud and clear, buddy, jumping onto the curb!",
  "My heart! Don't lay on the horn right behind somebody!",
  "Alright, alright, you've got the right of way!",
  "Goodness—my ears are ringing!",
  "Moving, moving! Don't flatten me!",
  "Okay! Message received!",
};
constexpr std::array<const char*, 8> kHornSarcasticNosy = {
  "Yeah, honk harder, genius—maybe the traffic'll evaporate!",
  "Ooh, big boy found the steering wheel button! Congrats!",
  "Lay on that horn again and see how fast nobody cares!",
  "Beep beep! Look at me, I'm impatient in traffic!",
  "Does honking burn calories for you or is that your whole personality?",
  "Real melodic, Mozart—try using the brake pedal instead!",
  "Honking at pedestrians? Peak Westgate entitlement.",
  "Yo chill with the horn, you're blowing out my mic audio!",
};
constexpr std::array<const char*, 8> kHornHotheadTough = {
  "HONK AT ME ONE MORE TIME! STEP OUT THE CAR AND SAY IT!",
  "Keep leaning on that horn and I'll rip your side mirror clean off!",
  "Put it in park, tough guy—let's see how loud you are on foot!",
  "Don't honk at me! Step out that door and catch this fade!",
  "You honking at ME?! Pull over right now, coward!",
  "Brave behind a windshield, huh?! Get out here!",
  "Touch that horn again and I'm dragging you through the window!",
  "Wrong guy to beep at—park that tin can and square up!",
};

constexpr std::array<const char*, 10> kVehicleCrashShock = {
  "HOLY CRAP—DID YOU HEAR THAT CRUNCH?!",
  "MASSIVE WRECK! SOMEBODY CHECK IF ANYONE'S TRAPPED!",
  "Whoa! Shredded metal everywhere—call Fire & Rescue!",
  "Goodbye insurance premium! That thing got TOTALED!",
  "Ooh, brutal impact! Airbags definitely popped on that one!",
  "Back up! Fuel line might be leaking after a hit that hard!",
  "Only in Westgate do people crash that hard on a straight road!",
  "My ears! Sounded like two freight trains colliding!",
  "Yo film that bumper flying across the intersection!",
  "Somebody dial 911, that front end is accordion-folded!",
};

constexpr std::array<const char*, 8> kCarjackVictimFlee = {
  "HEY! WHAT ARE YOU—OKAY TAKE THE CAR, JUST DON'T SHOOT ME!",
  "MY RIDE! Take the keys, take it, just let me run!",
  "AHH! I just finished paying that car off! Help, carjacker!",
  "Don't hurt me! It's insured, take the whole thing!",
  "HEY GET OUT OF—whoa okay, never mind, it's yours, I'm running!",
  "POLICE! HE JUST YANKED ME OUT OF MY DRIVER SEAT!",
  "Not my baby! Please don't scratch the rims—HELP!",
  "Okay, okay, hands off me! Take the wheel, psycho!",
};
constexpr std::array<const char*, 6> kCarjackVictimFight = {
  "OH HELL NO—NOBODY STEALS MY WHIP! GET BACK HERE!",
  "YOU PICKED THE WRONG DRIVER TO JACK, PUNK! STEP OUT!",
  "THAT'S MY CAR, THIEF! I'M DRAGGING YOU RIGHT BACK OUT!",
  "STEAL MY RIDE IN FRONT OF MY FACE?! CATCH THESE HANDS!",
  "GET OUT OF MY SEAT RIGHT NOW OR WE'RE BRAWLING!",
  "MY BLOOD SWEAT AND TEARS PAID FOR THAT ENGINE—COME HERE!",
};
constexpr std::array<const char*, 8> kCarjackWitness = {
  "YO HE JUST GRAND-THEFT-AUTO'D THAT POOR DRIVER IN BROAD DAYLIGHT!",
  "Call WSPD! Broad-daylight carjacking right on the avenue!",
  "Whoa! Pulled the driver straight onto the asphalt and peeled out!",
  "Lock your doors everybody, dude's shopping for free cars!",
  "Did he seriously just steal a moving car?! Wild!",
  "Got the whole carjacking on PearPhone video—sending to dispatch!",
  "Get off the road, he just boosted that vehicle!",
  "Cold-blooded! Yanked 'em out at the light and hit the gas!",
};

constexpr std::array<const char*, 10> kNiceRideCompliment = {
  "SHEEEESH! Listen to that exhaust note—pure music!",
  "Okay big money! Cleanest spec I've seen in Westgate all week!",
  "Yo, wait up—let me snap a photo of that ride for my story!",
  "Damn, what do you do for a living and are you hiring?!",
  "Rev it once for the block, boss! That paint is dripping!",
  "Now THAT is how you pull up to Downtown Westgate!",
  "Zero to felony in two point eight seconds—sweet machine!",
  "Look at the clearcoat reflection on that hood... unreal!",
  "Goals right there. One good BAWSAQ trade and I'm buying one too!",
  "Cleanest whip on the coast, hands down!",
};

// ---------------------------------------------------------------------------
// 9. Suit, Corpse, Sirens & Weather Reactions
// ---------------------------------------------------------------------------
constexpr std::array<const char*, 8> kSharpSuitPositive = {
  "Okay Savile Row! Tailoring on that suit is razor-sharp, boss!",
  "Looking like a million bucks walking down the avenue!",
  "Respect the drip—Vanguard Tailors did their thing on that cut!",
  "Whoa, dressed like CEO of the whole coastline!",
  "Clean lapel, clean shoes—somebody means serious business.",
  "Okay Mr. Executive, save some style for the rest of us!",
  "Sharpest fit on the block, no contest.",
  "Look at that bespoke stitching—pure class!",
};
constexpr std::array<const char*, 6> kSharpSuitSarcastic = {
  "Nice suit—are you closing a merger or burying a witness?",
  "Wearing three grand of wool in coastal humidity? Bold choice.",
  "Look out, Wall Street meets hitman chic coming through.",
  "Did the suit come with a trust fund or a body count?",
  "Very dapper. Still gotta wait for the walk sign like the rest of us.",
  "All dressed up with whole neighborhoods to terrorize, huh?",
};

constexpr std::array<const char*, 10> kCorpseShock = {
  "OH MY GOD—IS HE CARRYING A DEAD BODY OVER HIS SHOULDER?!",
  "SWEET JESUS THAT'S A CORPSE! RUN! CALL HOMICIDE!",
  "WHAT THE HELL?! HE'S LUGGING A BODY DOWN THE SIDEWALK!",
  "DON'T MAKE EYE CONTACT—THAT GUY'S GOT A LITERAL BODY ON HIM!",
  "911! MURDERER WALKING RIGHT DOWN THE STREET WITH THE VICTIM!",
  "OH GOD I'M GONNA BE SICK—GET AWAY FROM HIM!",
  "NOPE! BROAD DAYLIGHT BODY DISPOSAL—I SAW NOTHING, I'M RUNNING!",
  "SOMEBODY SCREAM FOR THE COPS, THAT MAN IS DEAD!",
  "HOLY MOTHER OF—RUN BEFORE WE'RE NEXT!",
  "HE'S GOT A DEAD GUY! SCATTER!",
};

constexpr std::array<const char*, 10> kWantedSirens = {
  "Hear all those sirens?! Whole WSPD fleet is converging on this block!",
  "Whoa, choppers and cruisers everywhere—somebody kicked the hornet's nest!",
  "Clear the sidewalk, police pursuit coming in hot!",
  "Five-O rolling deep today! Better get behind a sturdy wall!",
  "Yo, whoever they're chasing has half the precinct on their bumper!",
  "Sirens non-stop! Just another peaceful afternoon in Westgate Bay!",
  "Keep filming, WSPD SWAT trucks just turned onto the avenue!",
  "Get indoors before the crossfire starts—cops are swarming!",
  "Ten bucks says the driver still loses 'em in the harbor alleys!",
  "Headlights and strobes lighting up the whole street—move back!",
};

constexpr std::array<const char*, 10> kWeatherComments = {
  "Of course it starts pouring the ONE day I wear suede shoes...",
  "Westgate rain hits different under the streetlights though, kinda cinematic.",
  "Careful on the crosswalk paint—wet asphalt's slick as ice right now!",
  "Man, this storm rolled off the ocean in like four minutes flat!",
  "Wish I grabbed a cab instead of walking six blocks in this weather...",
  "Freezing out here! Need hot ramen and a dry jacket ASAP.",
  "Neon reflections on the wet avenue look straight out of a movie tonight.",
  "My umbrella flipped inside-out two blocks back—I give up!",
  "Visibility's dropping fast, hope these drivers turn their headlights on.",
  "Late-night Westgate air always smells like sea salt and bad decisions.",
};

const char* speakerTagForPersonality(NpcPersonality p) {
  switch (p) {
    case NpcPersonality::Friendly:  return "LOCAL CITIZEN";
    case NpcPersonality::Timid:     return "NERVOUS PEDESTRIAN";
    case NpcPersonality::Sarcastic: return "CYNICAL LOCAL";
    case NpcPersonality::Hothead:   return "STREET HOTHEAD";
    case NpcPersonality::Tough:     return "TOUGH LOCAL";
    case NpcPersonality::Nosy:      return "BYSTANDER";
  }
  return "CITIZEN";
}

} // namespace

const char* npcPersonalityLabel(NpcPersonality p) {
  switch (p) {
    case NpcPersonality::Friendly:  return "Friendly";
    case NpcPersonality::Timid:     return "Timid";
    case NpcPersonality::Sarcastic: return "Sarcastic";
    case NpcPersonality::Hothead:   return "Hothead";
    case NpcPersonality::Tough:     return "Tough";
    case NpcPersonality::Nosy:      return "Nosy";
  }
  return "Friendly";
}

void assignNpcPersonalityAndVoice(
  uint32_t seed,
  uint8_t modelKindRaw,
  bool isIndustrial,
  bool isCoastal,
  NpcPersonality& outPersonality,
  float& outVoicePitch
) {
  const uint32_t h1 = hashNpcSeed(seed * 2654435761u + 0x9E3779B9u);
  const uint32_t h2 = hashNpcSeed(h1 + 0x85EBCA6Bu);
  const uint32_t roll = h1 % 100u;

  // Model kinds: 1=Civilian, 3=Security, 5=Construction, 6=Sports, 7=Delivery, 8=Firefighter
  if (modelKindRaw == 3u || modelKindRaw == 8u) {
    // Off-duty security / fire-rescue lean Tough or Hothead or Friendly
    if (roll < 46u) outPersonality = NpcPersonality::Tough;
    else if (roll < 74u) outPersonality = NpcPersonality::Hothead;
    else outPersonality = NpcPersonality::Friendly;
  } else if (isIndustrial || modelKindRaw == 5u) {
    // Harbor / Construction district has grittier Hotheads, Tough workers & Sarcastic locals
    if (roll < 28u) outPersonality = NpcPersonality::Hothead;
    else if (roll < 56u) outPersonality = NpcPersonality::Tough;
    else if (roll < 76u) outPersonality = NpcPersonality::Sarcastic;
    else if (roll < 90u) outPersonality = NpcPersonality::Friendly;
    else outPersonality = NpcPersonality::Timid;
  } else if (isCoastal) {
    // Beachfront / Promenade has Nosy vloggers, Friendly locals, Athletes & Hotheads
    if (roll < 24u) outPersonality = NpcPersonality::Friendly;
    else if (roll < 46u) outPersonality = NpcPersonality::Nosy;
    else if (roll < 64u) outPersonality = NpcPersonality::Sarcastic;
    else if (roll < 80u) outPersonality = NpcPersonality::Hothead;
    else if (roll < 92u) outPersonality = NpcPersonality::Timid;
    else outPersonality = NpcPersonality::Tough;
  } else {
    // Balanced citywide mix (~19% Hothead + ~13% Tough = ~32% willing to scrap if pushed; ~21% Timid runners; ~47% Friendly/Sarcastic/Nosy)
    if (roll < 19u) outPersonality = NpcPersonality::Friendly;
    else if (roll < 40u) outPersonality = NpcPersonality::Timid;
    else if (roll < 57u) outPersonality = NpcPersonality::Sarcastic;
    else if (roll < 76u) outPersonality = NpcPersonality::Hothead;
    else if (roll < 89u) outPersonality = NpcPersonality::Tough;
    else outPersonality = NpcPersonality::Nosy;
  }

  // Diverse vocal fundamental pitch: baritones (0.74..0.95), tenors/altos (0.96..1.18), sopranos (1.19..1.40)
  const float uPitch = static_cast<float>(h2 & 0xFFFFu) / 65535.0f;
  if (outPersonality == NpcPersonality::Tough || outPersonality == NpcPersonality::Hothead) {
    outVoicePitch = 0.74f + uPitch * 0.42f;
  } else if (outPersonality == NpcPersonality::Timid) {
    outVoicePitch = 0.94f + uPitch * 0.44f;
  } else {
    outVoicePitch = 0.80f + uPitch * 0.56f;
  }
}

NpcBarkSelection pickNpcReactionLine(
  NpcPersonality p,
  NpcReactionEvent event,
  uint32_t seed
) {
  const uint32_t h = hashNpcSeed(seed * 747796405u + static_cast<uint32_t>(event) * 1013904223u + static_cast<uint32_t>(p) * 374761393u);
  const char* tag = speakerTagForPersonality(p);

  switch (event) {
    case NpcReactionEvent::AmbientChatter:
      return {pickFrom(kAmbientChatter, h), tag, NpcVoiceTone::CalmChat};
    case NpcReactionEvent::SocialReply:
      return {pickFrom(kSocialReplies, h), tag, NpcVoiceTone::FriendlyGreet};

    case NpcReactionEvent::ProximityGreet:
      switch (p) {
        case NpcPersonality::Friendly:  return {pickFrom(kGreetFriendly, h), tag, NpcVoiceTone::FriendlyGreet};
        case NpcPersonality::Timid:     return {pickFrom(kGreetTimid, h), tag, NpcVoiceTone::CalmChat};
        case NpcPersonality::Sarcastic: return {pickFrom(kGreetSarcastic, h), tag, NpcVoiceTone::SarcasticQuip};
        case NpcPersonality::Hothead:   return {pickFrom(kGreetHothead, h), tag, NpcVoiceTone::AnnoyedSnap};
        case NpcPersonality::Tough:     return {pickFrom(kGreetTough, h), tag, NpcVoiceTone::CalmChat};
        case NpcPersonality::Nosy:      return {pickFrom(kGreetNosy, h), tag, NpcVoiceTone::ImpressedHype};
      }
      break;

    case NpcReactionEvent::PersonalSpaceStare:
      switch (p) {
        case NpcPersonality::Friendly:  return {pickFrom(kStareFriendly, h), tag, NpcVoiceTone::CalmChat};
        case NpcPersonality::Timid:     return {pickFrom(kStareTimid, h), tag, NpcVoiceTone::TerrifiedScream};
        case NpcPersonality::Sarcastic: return {pickFrom(kStareSarcastic, h), tag, NpcVoiceTone::SarcasticQuip};
        case NpcPersonality::Hothead:   return {pickFrom(kStareHothead, h), tag, NpcVoiceTone::AggressiveShout};
        case NpcPersonality::Tough:     return {pickFrom(kStareTough, h), tag, NpcVoiceTone::AnnoyedSnap};
        case NpcPersonality::Nosy:      return {pickFrom(kStareNosy, h), tag, NpcVoiceTone::ImpressedHype};
      }
      break;

    case NpcReactionEvent::ShoulderBump:
      switch (p) {
        case NpcPersonality::Friendly:  return {pickFrom(kBumpFriendly, h), tag, NpcVoiceTone::AnnoyedSnap};
        case NpcPersonality::Timid:     return {pickFrom(kBumpTimid, h), tag, NpcVoiceTone::TerrifiedScream};
        case NpcPersonality::Sarcastic: return {pickFrom(kBumpSarcastic, h), tag, NpcVoiceTone::SarcasticQuip};
        case NpcPersonality::Hothead:   return {pickFrom(kBumpHothead, h), "STREET BRAWLER", NpcVoiceTone::AggressiveShout};
        case NpcPersonality::Tough:     return {pickFrom(kBumpTough, h), tag, NpcVoiceTone::AggressiveShout};
        case NpcPersonality::Nosy:      return {pickFrom(kBumpNosy, h), tag, NpcVoiceTone::AnnoyedSnap};
      }
      break;

    case NpcReactionEvent::WeaponAimedAt:
      if (p == NpcPersonality::Hothead && (h % 100u) < 42u) {
        return {pickFrom(kWeaponAimedDefiant, h), tag, NpcVoiceTone::AggressiveShout};
      }
      return {pickFrom(kWeaponAimedTerror, h), tag, NpcVoiceTone::TerrifiedScream};

    case NpcReactionEvent::WeaponBrandished:
      return {pickFrom(kWeaponBrandished, h), tag,
              (p == NpcPersonality::Timid) ? NpcVoiceTone::TerrifiedScream : NpcVoiceTone::AnnoyedSnap};

    case NpcReactionEvent::GunfirePanic:
      return {pickFrom(kGunfirePanic, h), "PANICKED CITIZEN", NpcVoiceTone::TerrifiedScream};

    case NpcReactionEvent::MeleeBrawlWitness:
      if (p == NpcPersonality::Nosy || p == NpcPersonality::Sarcastic) {
        return {pickFrom(kMeleeWitnessNosy, h), "BYSTANDER FILMING", NpcVoiceTone::ImpressedHype};
      }
      return {pickFrom(kMeleeWitnessGeneral, h), tag, NpcVoiceTone::AnnoyedSnap};

    case NpcReactionEvent::BrawlerStartFight:
      return {pickFrom(kBrawlerStartFight, h), "STREET BRAWLER", NpcVoiceTone::AggressiveShout};

    case NpcReactionEvent::BrawlerCombatTaunt:
      return {pickFrom(kBrawlerTaunts, h), "STREET BRAWLER", NpcVoiceTone::AggressiveShout};

    case NpcReactionEvent::BrawlerRetreat:
      return {pickFrom(kBrawlerRetreat, h), tag, NpcVoiceTone::TerrifiedScream};

    case NpcReactionEvent::PainReaction:
      return {pickFrom(kPainReactions, h), tag, NpcVoiceTone::PainGrunt};

    case NpcReactionEvent::RecklessNearMiss:
      return {pickFrom(kRecklessNearMiss, h), tag,
              (p == NpcPersonality::Timid) ? NpcVoiceTone::TerrifiedScream : NpcVoiceTone::AggressiveShout};

    case NpcReactionEvent::CarHornHonked:
      if (p == NpcPersonality::Hothead || p == NpcPersonality::Tough) {
        return {pickFrom(kHornHotheadTough, h), tag, NpcVoiceTone::AggressiveShout};
      }
      if (p == NpcPersonality::Sarcastic || p == NpcPersonality::Nosy) {
        return {pickFrom(kHornSarcasticNosy, h), tag, NpcVoiceTone::SarcasticQuip};
      }
      return {pickFrom(kHornFriendlyTimid, h), tag, NpcVoiceTone::TerrifiedScream};

    case NpcReactionEvent::VehicleCrashShock:
      return {pickFrom(kVehicleCrashShock, h), tag,
              (p == NpcPersonality::Nosy) ? NpcVoiceTone::ImpressedHype : NpcVoiceTone::TerrifiedScream};

    case NpcReactionEvent::CarjackVictim:
      if (p == NpcPersonality::Hothead || p == NpcPersonality::Tough) {
        return {pickFrom(kCarjackVictimFight, h), "CARJACKED DRIVER", NpcVoiceTone::AggressiveShout};
      }
      return {pickFrom(kCarjackVictimFlee, h), "CARJACKED DRIVER", NpcVoiceTone::TerrifiedScream};

    case NpcReactionEvent::CarjackWitness:
      return {pickFrom(kCarjackWitness, h), tag, NpcVoiceTone::TerrifiedScream};

    case NpcReactionEvent::NiceRideCompliment:
      return {pickFrom(kNiceRideCompliment, h), tag, NpcVoiceTone::ImpressedHype};

    case NpcReactionEvent::SharpSuitComment:
      if (p == NpcPersonality::Sarcastic || p == NpcPersonality::Hothead) {
        return {pickFrom(kSharpSuitSarcastic, h), tag, NpcVoiceTone::SarcasticQuip};
      }
      return {pickFrom(kSharpSuitPositive, h), tag, NpcVoiceTone::FriendlyGreet};

    case NpcReactionEvent::CorpseShock:
      return {pickFrom(kCorpseShock, h), "HORRIFIED WITNESS", NpcVoiceTone::TerrifiedScream};

    case NpcReactionEvent::WantedSirens:
      return {pickFrom(kWantedSirens, h), tag,
              (p == NpcPersonality::Nosy) ? NpcVoiceTone::ImpressedHype : NpcVoiceTone::AnnoyedSnap};

    case NpcReactionEvent::WeatherComment:
      return {pickFrom(kWeatherComments, h), tag, NpcVoiceTone::CalmChat};
  }

  return {pickFrom(kAmbientChatter, h), tag, NpcVoiceTone::CalmChat};
}

size_t totalAuthoredNpcVoiceLineCount() {
  return kAmbientChatter.size() + kSocialReplies.size() +
         kGreetFriendly.size() + kGreetTimid.size() + kGreetSarcastic.size() +
         kGreetHothead.size() + kGreetTough.size() + kGreetNosy.size() +
         kStareFriendly.size() + kStareTimid.size() + kStareSarcastic.size() +
         kStareHothead.size() + kStareTough.size() + kStareNosy.size() +
         kBumpFriendly.size() + kBumpTimid.size() + kBumpSarcastic.size() +
         kBumpHothead.size() + kBumpTough.size() + kBumpNosy.size() +
         kBrawlerStartFight.size() + kBrawlerTaunts.size() + kBrawlerRetreat.size() +
         kWeaponAimedTerror.size() + kWeaponAimedDefiant.size() +
         kWeaponBrandished.size() + kGunfirePanic.size() +
         kMeleeWitnessNosy.size() + kMeleeWitnessGeneral.size() + kPainReactions.size() +
         kRecklessNearMiss.size() + kHornFriendlyTimid.size() +
         kHornSarcasticNosy.size() + kHornHotheadTough.size() +
         kVehicleCrashShock.size() + kCarjackVictimFlee.size() +
         kCarjackVictimFight.size() + kCarjackWitness.size() +
         kNiceRideCompliment.size() + kSharpSuitPositive.size() + kSharpSuitSarcastic.size() +
         kCorpseShock.size() + kWantedSirens.size() + kWeatherComments.size();
}

} // namespace westgate
