/*
 Copyright (c) 2026 Francois ND
 based on code of OpenSpades (c) yvt 2013.

 This file is part of ZeroSpades, a fork of OpenSpades.

 ZeroSpades is free software: you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation, either version 3 of the License, or
 (at your option) any later version.

 ZeroSpades is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.

 You should have received a copy of the GNU General Public License
 along with ZeroSpades.	 If not, see <http://www.gnu.org/licenses/>.

 */

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <unordered_set>
#include <vector>

#include "TrainingGround.h"

#include "Client.h"
#include "Fonts.h"
#include "GameMap.h"
#include "Grenade.h"
#include "IFont.h"
#include "IRenderer.h"
#include "Player.h"
#include "Weapon.h"
#include "World.h"
#include <Core/Debug.h>
#include <Core/Settings.h>
#include <Core/Strings.h>
#include <Imports/SDL.h>

// Set when the tutorial has been played to its end.
DEFINE_SPADES_SETTING(cg_tutorialDone, "0");
// Set once the tutorial has been offered, taken or not, so it is offered once.
DEFINE_SPADES_SETTING(cg_tutorialOffered, "0");

SPADES_SETTING(cg_mouseSensitivity);
SPADES_SETTING(cg_mouseAccel);
SPADES_SETTING(cg_invertMouseY);
SPADES_SETTING(cg_holdAimDownSight);
SPADES_SETTING(cg_keyAttack);
SPADES_SETTING(cg_keyAltAttack);
SPADES_SETTING(cg_keyToolSpade);
SPADES_SETTING(cg_keyToolBlock);
SPADES_SETTING(cg_keyToolWeapon);
SPADES_SETTING(cg_keyToolGrenade);
SPADES_SETTING(cg_keyReloadWeapon);
SPADES_SETTING(cg_keyMoveLeft);
SPADES_SETTING(cg_keyMoveRight);
SPADES_SETTING(cg_keyMoveForward);
SPADES_SETTING(cg_keyMoveBackward);
SPADES_SETTING(cg_keyJump);
SPADES_SETTING(cg_keyCrouch);
SPADES_SETTING(cg_keySprint);
SPADES_SETTING(cg_keyPieMenu);
SPADES_SETTING(cg_keyTeamPing);
SPADES_SETTING(cg_keyLimbo);

namespace spades {
	namespace client {
		namespace {
			// ── The ground ──────────────────────────────────────────────────
			//
			// An island in an empty sea, laid out along +x: a walled corridor the
			// tutorial walks down, opening onto the range. `z` grows downwards, so
			// the ground's top layer is the smallest solid `z`.

			/** The top layer of the ground: where feet stand. */
			constexpr int kGround = 50;

			// The corridor, the space between its walls.
			constexpr int kCorridorX0 = 195;
			constexpr int kCorridorY0 = 252;
			constexpr int kCorridorY1 = 260;
			constexpr int kCentreY = 256;
			constexpr int kWallTop = 44;

			constexpr int kStartX = 200;
			constexpr int kLookUpX = 210;
			constexpr int kLookUpZ = 40;
			constexpr int kLookDownX = 203;
			constexpr int kWalkLineX = 222;
			constexpr int kTunnelX0 = 236;
			constexpr int kTunnelX1 = 244;
			constexpr int kSprintLineX = 262;
			constexpr int kDigWallX0 = 270;
			constexpr int kDigWallX1 = 272;
			constexpr int kGapX0 = 284;
			constexpr int kGapX1 = 289;
			constexpr int kGapFloor = 56;

			// The range, the space between its walls.
			constexpr int kRangeX0 = 298;
			constexpr int kRangeX1 = 383;
			constexpr int kRangeY0 = 240;
			constexpr int kRangeY1 = 272;
			constexpr int kFiringLineX = 304;

			constexpr int kPitX0 = 312;
			constexpr int kPitX1 = 317;
			constexpr int kPitY0 = 264;
			constexpr int kPitY1 = 269;
			constexpr int kPitFloor = 53;

			constexpr int kPadX0 = 299;
			constexpr int kPadX1 = 302;
			constexpr int kPadY0 = 268;
			constexpr int kPadY1 = 271;

			constexpr int kIslandX0 = 184;
			constexpr int kIslandX1 = 394;
			constexpr int kIslandY0 = 230;
			constexpr int kIslandY1 = 282;

			struct TargetSpot {
				int x, y;
			};
			constexpr TargetSpot kTargets[] = {{322, 250}, {340, 256}, {360, 262}};
			constexpr int kMovingTargetX = 350;
			constexpr float kMovingTargetSwing = 11.0F;
			constexpr TargetSpot kTeammate = {308, 244};

			uint32_t Rgb(int r, int g, int b) {
				return IntVectorToColor(MakeIntVector3(r, g, b)) | (100UL << 24);
			}

			/** The same colour, a little different on every block, so that a wall
			 * reads as blocks and not as one flat slab. */
			uint32_t Speckled(int r, int g, int b, int x, int y, int z, int amount = 10) {
				uint32_t h = static_cast<uint32_t>(x) * 73856093U ^
							 static_cast<uint32_t>(y) * 19349663U ^
							 static_cast<uint32_t>(z) * 83492791U;
				int d = static_cast<int>((h >> 8) % static_cast<uint32_t>(amount * 2 + 1)) - amount;
				return Rgb(Clamp(r + d, 0, 255), Clamp(g + d, 0, 255), Clamp(b + d, 0, 255));
			}

			class Builder {
				GameMap& map;

			public:
				explicit Builder(GameMap& m) : map(m) {}

				void Fill(int x0, int y0, int z0, int x1, int y1, int z1, int r, int g, int b,
						  int speckle = 10) {
					for (int x = x0; x <= x1; x++)
					for (int y = y0; y <= y1; y++)
					for (int z = z0; z <= z1; z++)
						map.Set(x, y, z, true, Speckled(r, g, b, x, y, z, speckle), true);
				}

				void Paint(int x0, int y0, int z0, int x1, int y1, int z1, int r, int g, int b) {
					Fill(x0, y0, z0, x1, y1, z1, r, g, b, 0);
				}

				void Clear(int x0, int y0, int z0, int x1, int y1, int z1) {
					for (int x = x0; x <= x1; x++)
					for (int y = y0; y <= y1; y++)
					for (int z = z0; z <= z1; z++)
						map.Set(x, y, z, false, 0, true);
				}

				void Wall(int x0, int y0, int x1, int y1, int top = kWallTop) {
					Fill(x0, y0, top, x1, y1, kGround - 1, 176, 178, 184, 6);
				}
			};

			Handle<GameMap> BuildTrainingMap() {
				Handle<GameMap> handle = Handle<GameMap>::New();
				GameMap& map = *handle;
				Builder b(map);
				const int bottom = map.Depth() - 1;

				// The sea bed, then the island standing on it.
				b.Fill(0, 0, bottom, map.Width() - 1, map.Height() - 1, bottom, 40, 70, 90, 4);
				b.Fill(kIslandX0, kIslandY0, kGround + 1, kIslandX1, kIslandY1, bottom, 110, 84,
					   58);
				b.Fill(kIslandX0, kIslandY0, kGround, kIslandX1, kIslandY1, kGround, 70, 132, 62);

				// A paved floor inside the walls, and under them: a pit dug along a
				// wall would otherwise show a seam of grass.
				b.Fill(kCorridorX0 - 1, kCorridorY0 - 1, kGround, kRangeX0, kCorridorY1 + 1,
					   kGround, 150, 150, 150, 5);
				b.Fill(kRangeX0, kRangeY0 - 1, kGround, kRangeX1 + 1, kRangeY1 + 1, kGround, 150,
					   150, 150, 5);

				// ── The corridor ──
				b.Wall(kCorridorX0 - 1, kCorridorY0 - 1, kRangeX0, kCorridorY0 - 1);
				b.Wall(kCorridorX0 - 1, kCorridorY1 + 1, kRangeX0, kCorridorY1 + 1);
				b.Wall(kCorridorX0 - 1, kCorridorY0 - 1, kCorridorX0 - 1, kCorridorY1 + 1);

				// Looking up and down: a light on a beam overhead, a mark underfoot.
				b.Wall(kLookUpX, kCorridorY0 - 1, kLookUpX, kCorridorY0 - 1, kLookUpZ);
				b.Wall(kLookUpX, kCorridorY1 + 1, kLookUpX, kCorridorY1 + 1, kLookUpZ);
				b.Fill(kLookUpX, kCorridorY0, kLookUpZ, kLookUpX, kCorridorY1, kLookUpZ, 120, 120,
					   126, 4);
				b.Paint(kLookUpX, kCentreY - 1, kLookUpZ, kLookUpX, kCentreY + 1, kLookUpZ, 255,
						220, 40);
				b.Paint(kLookDownX, kCentreY - 1, kGround, kLookDownX + 1, kCentreY + 1, kGround,
						230, 50, 50);

				// Turning: a mark in each wall, level with the eyes.
				b.Paint(kStartX - 1, kCorridorY0 - 1, kGround - 4, kStartX + 1, kCorridorY0 - 1,
						kGround - 2, 50, 110, 255);
				b.Paint(kStartX - 1, kCorridorY1 + 1, kGround - 4, kStartX + 1, kCorridorY1 + 1,
						kGround - 2, 255, 140, 30);

				// Lines to walk and to sprint to.
				b.Paint(kWalkLineX, kCorridorY0, kGround, kWalkLineX, kCorridorY1, kGround, 245,
						245, 245);
				b.Paint(kSprintLineX, kCorridorY0, kGround, kSprintLineX, kCorridorY1, kGround,
						245, 245, 245);

				// A tunnel two blocks high: too low to walk into standing.
				b.Fill(kTunnelX0, kCorridorY0, kWallTop, kTunnelX1, kCorridorY1, kGround - 3, 90,
					   92, 100, 6);

				// A wall of earth to dig through.
				b.Fill(kDigWallX0, kCorridorY0, kWallTop, kDigWallX1, kCorridorY1, kGround - 1,
					   128, 92, 60, 12);

				// A gap to bridge, with steps out of it for whoever falls in.
				b.Clear(kGapX0, kCorridorY0, kGround, kGapX1, kCorridorY1, kGapFloor - 1);
				b.Fill(kGapX0, kCorridorY0, kGapFloor, kGapX1, kCorridorY1, kGapFloor, 96, 72, 50);
				for (int i = 0; i <= kGapX1 - kGapX0; i++) {
					b.Fill(kGapX0 + i, kCorridorY0, kGapFloor - 1 - i, kGapX0 + i,
						   kCorridorY0 + 1, kGapFloor - 1, 140, 140, 140, 5);
				}

				// ── The range ──
				b.Wall(kRangeX0, kRangeY0 - 1, kRangeX1 + 1, kRangeY0 - 1);
				b.Wall(kRangeX0, kRangeY1 + 1, kRangeX1 + 1, kRangeY1 + 1);
				b.Wall(kRangeX0, kRangeY0 - 1, kRangeX0, kCorridorY0 - 1);
				b.Wall(kRangeX0, kCorridorY1 + 1, kRangeX0, kRangeY1 + 1);
				// The backstop, taller than the rest.
				b.Wall(kRangeX1 + 1, kRangeY0 - 1, kRangeX1 + 1, kRangeY1 + 1, kWallTop - 4);

				b.Paint(kFiringLineX, kRangeY0, kGround, kFiringLineX, kRangeY1, kGround, 245,
						245, 245);
				// A darker stripe every twenty blocks, to judge the distance by.
				for (int x = kFiringLineX + 20; x < kRangeX1; x += 20)
					b.Paint(x, kRangeY0, kGround, x, kRangeY1, kGround, 96, 96, 100);

				// Where the targets stand.
				for (const TargetSpot& t : kTargets)
					b.Paint(t.x - 1, t.y - 1, kGround, t.x + 1, t.y + 1, kGround, 60, 160, 70);
				b.Paint(kMovingTargetX, kRangeY0 + 3, kGround, kMovingTargetX, kRangeY1 - 3,
						kGround, 60, 160, 70);
				b.Paint(kTeammate.x - 1, kTeammate.y - 1, kGround, kTeammate.x + 1,
						kTeammate.y + 1, kGround, 70, 110, 230);

				// A pit for grenades, rimmed in red, with steps out.
				b.Paint(kPitX0 - 1, kPitY0 - 1, kGround, kPitX1 + 1, kPitY1 + 1, kGround, 220, 50,
						50);
				b.Clear(kPitX0, kPitY0, kGround, kPitX1, kPitY1, kPitFloor - 1);
				b.Fill(kPitX0, kPitY0, kPitFloor, kPitX1, kPitY1, kPitFloor, 96, 72, 50);
				for (int i = 0; i < kPitFloor - kGround; i++) {
					b.Fill(kPitX0 + i, kPitY0, kPitFloor - 1 - i, kPitX0 + i, kPitY0,
						   kPitFloor - 1, 140, 140, 140, 5);
				}

				// The pad that restocks whoever stands on it.
				b.Paint(kPadX0, kPadY0, kGround, kPadX1, kPadY1, kGround, 40, 210, 220);

				return handle;
			}

			Vector3 FeetAt(int x, int y) {
				return MakeVector3(x + 0.5F, y + 0.5F, static_cast<float>(kGround));
			}

			// ── Keys ────────────────────────────────────────────────────────
			//
			// The tutorial asks its own questions with Enter and the two arrow keys
			// and nothing else. A letter would be somebody's binding (A strafes, H
			// zooms the chat), and would sit under a different finger on every
			// keyboard layout.

			bool IsEnter(const std::string& key) {
				return EqualsIgnoringCase(key, "Enter") || EqualsIgnoringCase(key, "Keypad Enter");
			}
			bool IsLeftArrow(const std::string& key) { return EqualsIgnoringCase(key, "Left"); }
			bool IsRightArrow(const std::string& key) { return EqualsIgnoringCase(key, "Right"); }

			/** Space has several spellings: the key event's own, and those a
			 * binding may be written with. */
			std::string CanonicalKey(const std::string& key) {
				if (key == " " || EqualsIgnoringCase(key, "space") ||
					EqualsIgnoringCase(key, "spacebar") || EqualsIgnoringCase(key, "spacekey"))
					return "space";
				return key;
			}

			bool SameKey(const std::string& a, const std::string& b) {
				return !a.empty() && !b.empty() &&
					   EqualsIgnoringCase(CanonicalKey(a), CanonicalKey(b));
			}

			/** A binding as the player would say it. */
			std::string KeyLabel(const std::string& key) {
				if (key.empty())
					return _Tr("Client", "unbound");
				if (CanonicalKey(key) == "space")
					return "SPACE";
				if (EqualsIgnoringCase(key, "LeftMouseButton"))
					return _Tr("Client", "LEFT CLICK");
				if (EqualsIgnoringCase(key, "RightMouseButton"))
					return _Tr("Client", "RIGHT CLICK");
				if (EqualsIgnoringCase(key, "MiddleMouseButton"))
					return _Tr("Client", "MIDDLE CLICK");
				if (IsLeftArrow(key))
					return _Tr("Client", "LEFT ARROW");
				if (IsRightArrow(key))
					return _Tr("Client", "RIGHT ARROW");
				if (EqualsIgnoringCase(key, "Up"))
					return _Tr("Client", "UP ARROW");
				if (EqualsIgnoringCase(key, "Down"))
					return _Tr("Client", "DOWN ARROW");

				// A binding names where the key is, not what is printed on it: on an
				// AZERTY keyboard the key bound as "w" is the one marked Z. Show the
				// player the marking.
				SDL_Scancode scancode = SDL_GetScancodeFromName(key.c_str());
				if (scancode != SDL_SCANCODE_UNKNOWN) {
					const char* printed = SDL_GetKeyName(SDL_GetKeyFromScancode(scancode));
					if (printed && printed[0] != '\0')
						return ToUpperCase(printed);
				}
				return ToUpperCase(key);
			}

			std::string Bracketed(const std::string& key) { return "[" + KeyLabel(key) + "]"; }

			/** Everything a key can be bound to while playing. The quick menu takes
			 * its key before most of these are looked at, so sharing a key with one
			 * of them would silence it. */
			const char* const kPlayBindings[] = {
			  "cg_keyAttack",		  "cg_keyAltAttack",	  "cg_keyToolSpade",
			  "cg_keyToolBlock",	  "cg_keyToolWeapon",	  "cg_keyToolGrenade",
			  "cg_keyReloadWeapon",	  "cg_keyFlashlight",	  "cg_keyLastTool",
			  "cg_keyMoveLeft",		  "cg_keyMoveRight",	  "cg_keyMoveForward",
			  "cg_keyMoveBackward",	  "cg_keyJump",			  "cg_keyCrouch",
			  "cg_keySprint",		  "cg_keySneak",		  "cg_keyCaptureColor",
			  "cg_keyGlobalChat",	  "cg_keyTeamChat",		  "cg_keyChatLog",
			  "cg_keyZoomChatLog",	  "cg_keyChangeMapScale", "cg_keyToggleMapZoom",
			  "cg_keyScoreboard",	  "cg_keyLimbo",		  "cg_keyScreenshot",
			  "cg_keySceneshot",	  "cg_keySaveMap",		  "cg_keyTeamOverlay",
			  "cg_keyTeamPing",		  "cg_keyVolumeUp",		  "cg_keyVolumeDown",
			  "cg_keyToggleHud",	  "cg_keyToggleLeftHand", "cg_keyPaletteLeft",
			  "cg_keyPaletteRight",	  "cg_keyPaletteUp",	  "cg_keyPaletteDown",
			  "cg_keyExtendedPalette", "cg_keyDemoRecord",	  "cg_keyStaffSpectating",
			};

			bool IsBoundWhilePlaying(const std::string& key) {
				for (const char* name : kPlayBindings) {
					Settings::ItemHandle binding(name, nullptr);
					if (SameKey(static_cast<std::string>(binding), key))
						return true;
				}
				return false;
			}

			/** The bindings a step names. One left empty could not be taught, so it
			 * gets its default back before the first card. */
			const char* const kTaughtBindings[] = {
			  "cg_keyAttack",	   "cg_keyAltAttack",	"cg_keyToolSpade",	 "cg_keyToolBlock",
			  "cg_keyToolWeapon",  "cg_keyToolGrenade", "cg_keyReloadWeapon", "cg_keyMoveLeft",
			  "cg_keyMoveRight",   "cg_keyMoveForward", "cg_keyMoveBackward", "cg_keyJump",
			  "cg_keyCrouch",	   "cg_keySprint",		"cg_keyTeamPing",
			};

			void RestoreEmptyTaughtBindings() {
				for (const char* name : kTaughtBindings) {
					Settings::ItemHandle binding(name, nullptr);
					if (static_cast<std::string>(binding).empty())
						binding = binding.GetDescriptor().defaultValue;
				}
			}

			/** The mouse speed as the setup screen would show it, without rounding
			 * away a value finer than a tenth. */
			std::string SpeedLabel(float speed) {
				char buf[16];
				bool tenth = std::abs(speed * 10.0F - std::round(speed * 10.0F)) < 0.005F;
				std::snprintf(buf, sizeof(buf), tenth ? "%.1f" : "%.2f", speed);
				return buf;
			}

			// ── The game ────────────────────────────────────────────────────

			class TrainingGround final : public LocalNetClient {
				enum class Step {
					LookUp,
					LookDown,
					LookConfirm,
					TurnBlue,
					TurnOrange,
					Speed,
					Acceleration,
					Walk,
					Jump,
					Crouch,
					Sprint,
					Dig,
					Build,
					Shoot,
					Reload,
					AimMode,
					Aim,
					Grenade,
					Ping,
					MenuKey,
					MenuUse,
					MenuTeammate,
					Finished,
					Count
				};

				/** Blocks that have to span the gap before it counts as bridged. */
				static constexpr int kBridgeBlocks = 4;

				TrainingMode mode;
				Step step = Step::LookUp;
				/** Seconds spent on the current step. */
				float stepTime = 0.0F;
				/** Seconds the step's condition has held, for those that must hold. */
				float heldTime = 0.0F;
				/** Seconds the green edge of a step just done stays up. */
				float praiseTime = 0.0F;
				float sinceRestock = 100.0F;
				float clock = 0.0F;
				float lastRefusalHint = -100.0F;

				// What the current step has seen so far.
				float rawLookY = 0.0F;
				bool lookDecided = false;
				bool sawJump = false;
				bool sawSprint = false;
				bool sawReload = false;
				bool pastGap = false;
				int gapBlocks = 0;
				int targetsDown = 0;
				/** When the ping key last went down with no ping to show for it yet,
				 * or negative. */
				float pingTriedAt = -1.0F;
				/** The key picked for the quick menu, until it is confirmed. */
				std::string menuKeyChoice;
				std::string notice;

				// Keys the game took as they went down: their release is its to take
				// too, or the client would see a key come up that never went down.
				std::vector<std::string> takenKeys;

				// The blocks the player has laid, which are theirs to take away again.
				std::unordered_set<uint32_t> laidBlocks;

				int movingTargetId = -1;
				int teammateId = -1;
				int totalTargetsDown = 0;

			public:
				TrainingGround(Client& c, const LocalGameSetup& s, TrainingMode m)
					: LocalNetClient(c, s), mode(m) {}

			protected:
				Handle<GameMap> LoadMap() override { return BuildTrainingMap(); }

				void GameStarted() override {
					if (mode == TrainingMode::Tutorial)
						RestoreEmptyTaughtBindings();

					const Vector3 back = MakeVector3(-1.0F, 0.0F, 0.0F);
					int n = 1;
					for (const TargetSpot& t : kTargets)
						AddDummy(1, FeetAt(t.x, t.y), back, _Tr("Client", "Target {0}", n++));
					movingTargetId = AddDummy(1, FeetAt(kMovingTargetX, kCentreY), back,
											  _Tr("Client", "Runner"));
					teammateId = AddDummy(0, FeetAt(kTeammate.x, kTeammate.y),
										  MakeVector3(0.0F, 1.0F, 0.0F),
										  _Tr("Client", "Teammate"));
				}

				bool InTutorial(Step s) const {
					return mode == TrainingMode::Tutorial && step == s;
				}

				// ── Steps ───────────────────────────────────────────────────

				void Advance() {
					if (step == Step::Finished)
						return;
					Enter(static_cast<Step>(static_cast<int>(step) + 1));
					praiseTime = 1.2F;
				}

				void Enter(Step next) {
					step = next;
					stepTime = 0.0F;
					heldTime = 0.0F;
					rawLookY = 0.0F;
					lookDecided = false;
					sawJump = false;
					sawSprint = false;
					sawReload = false;
					pastGap = false;
					gapBlocks = 0;
					targetsDown = 0;
					pingTriedAt = -1.0F;
					menuKeyChoice.clear();
					notice.clear();
					takenKeys.clear();

					// Dying sends the player back to the step they were on, not to
					// the start.
					switch (step) {
						case Step::Sprint: SetSpawn(FeetAt(kTunnelX1 + 3, kCentreY)); break;
						case Step::Dig: SetSpawn(FeetAt(kSprintLineX + 2, kCentreY)); break;
						case Step::Build: SetSpawn(FeetAt(kDigWallX1 + 4, kCentreY)); break;
						case Step::Shoot: SetSpawn(FeetAt(kRangeX0 + 3, kCentreY)); break;
						case Step::Finished: cg_tutorialDone = 1; break;
						default: break;
					}
				}

				bool Holds(bool condition, float dt, float seconds) {
					heldTime = condition ? heldTime + dt : 0.0F;
					return heldTime >= seconds;
				}

				void Update(float dt) override {
					clock += dt;
					sinceRestock += dt;
					praiseTime = std::max(0.0F, praiseTime - dt);

					// The runner paces its line whoever is watching.
					if (movingTargetId >= 0) {
						Vector3 feet = FeetAt(kMovingTargetX, kCentreY);
						feet.y += std::sin(clock * 0.7F) * kMovingTargetSwing;
						MoveDummy(movingTargetId, feet);
					}

					auto maybePlayer = GetLocalPlayer();
					if (!maybePlayer || !maybePlayer->IsAlive() || maybePlayer->IsSpectator())
						return;
					Player& p = *maybePlayer;
					Vector3 pos = p.GetPosition();
					Vector3 front = p.GetFront();

					// Off the island there is only the sea.
					if (pos.z > 60.0F) {
						Kill(GetLocalPlayerId(), GetLocalPlayerId(), KillTypeFall);
						return;
					}

					Restock(p, pos);

					if (mode != TrainingMode::Tutorial)
						return;

					stepTime += dt;
					switch (step) {
						case Step::LookUp:
							if (Holds(front.z < -0.45F, dt, 0.3F))
								Advance();
							break;
						case Step::LookDown:
							if (Holds(front.z > 0.45F, dt, 0.3F))
								Advance();
							break;
						case Step::TurnBlue:
							if (Holds(front.y < -0.8F, dt, 0.2F))
								Advance();
							break;
						case Step::TurnOrange:
							if (Holds(front.y > 0.8F, dt, 0.2F))
								Advance();
							break;
						case Step::Walk:
							if (pos.x >= kWalkLineX)
								Advance();
							break;
						case Step::Jump:
							if (sawJump)
								Advance();
							break;
						case Step::Crouch:
							if (pos.x >= kTunnelX1 + 2)
								Advance();
							break;
						case Step::Sprint:
							if (sawSprint && pos.x >= kSprintLineX)
								Advance();
							break;
						case Step::Dig:
							if (pos.x >= kDigWallX1 + 2)
								Advance();
							break;
						case Step::Build:
							// The steps out of the gap lead to the far side too: being
							// there is not enough, the bridge has to exist.
							pastGap = pos.x >= kGapX1 + 2;
							if (pastGap && gapBlocks >= kBridgeBlocks)
								Advance();
							break;
						case Step::Shoot:
							if (targetsDown >= 3)
								Advance();
							break;
						case Step::Reload:
							// Done when the reload is, so the next card does not ask
							// for the sight while the weapon is still busy.
							if (sawReload && !p.GetWeapon().IsReloading())
								Advance();
							break;
						case Step::Ping:
							if (pingTriedAt >= 0.0F && clock - pingTriedAt > 0.25F) {
								pingTriedAt = -1.0F;
								notice = _Tr("Client",
											 "Nothing there to mark. Aim at the ground or a wall.");
							}
							break;
						case Step::Finished:
							// The last card stays a while, then leaves the range to
							// the player.
							if (stepTime > 40.0F)
								mode = TrainingMode::Range;
							break;
						default: break;
					}
				}

				/** Nobody runs dry here: the pad refills on demand, and a step that
				 * needs something the player has used up hands it back. */
				void Restock(Player& p, Vector3 pos) {
					if (sinceRestock < 1.5F)
						return;

					Weapon& w = p.GetWeapon();
					bool onPad = pos.x >= kPadX0 && pos.x < kPadX1 + 1 && pos.y >= kPadY0 &&
								 pos.y < kPadY1 + 1;
					bool wants = w.GetStock() < w.GetMaxStock() || p.GetNumGrenades() < 3 ||
								 p.GetNumBlocks() < 50;
					bool empty = (w.GetAmmo() == 0 && w.GetStock() == 0) ||
								 p.GetNumGrenades() == 0 || p.GetNumBlocks() == 0;

					if ((onPad && wants) || empty) {
						RestockLocalPlayer();
						sinceRestock = 0.0F;
					}
				}

				// ── What the peer reports ───────────────────────────────────

				void MouseMoved(float dx, float dy) override {
					if (!InTutorial(Step::LookUp) || lookDecided)
						return;

					// Asked to look up, the player moves the mouse the way that means
					// "up" to them. Pulling it back is how a pilot does it: that
					// player wants the axis inverted. Only a clearly vertical move
					// says anything; a glance sideways that drifts a little does not.
					if (std::abs(dy) <= std::abs(dx) * 2.0F)
						return;
					rawLookY += dy;
					if (std::abs(rawLookY) < 250.0F)
						return;

					lookDecided = true;
					bool pulledBack = rawLookY > 0.0F;
					if (pulledBack != static_cast<bool>(cg_invertMouseY))
						cg_invertMouseY = pulledBack ? 1 : 0;
				}

				void PlayerInputSent(PlayerInput input) override {
					sawJump = sawJump || input.jump;
					sawSprint = sawSprint || input.sprint;
				}

				static uint32_t CellKey(const IntVector3& c) {
					return static_cast<uint32_t>(c.x) | static_cast<uint32_t>(c.y) << 10 |
						   static_cast<uint32_t>(c.z) << 20;
				}

				static bool SpansGap(const IntVector3& c) {
					return c.x >= kGapX0 && c.x <= kGapX1 && c.y >= kCorridorY0 &&
						   c.y <= kCorridorY1;
				}

				void BlocksChanged(const std::vector<IntVector3>& cells, bool created) override {
					for (const IntVector3& c : cells) {
						if (created) {
							laidBlocks.insert(CellKey(c));
							if (SpansGap(c))
								gapBlocks++;
						} else if (laidBlocks.erase(CellKey(c)) != 0 && SpansGap(c)) {
							gapBlocks--;
						}
					}
				}

				/** The ground is not the player's to take apart: a hole in the wrong
				 * wall would let them walk around a step, or out of the map. Only the
				 * wall of earth put there to be dug, and what they built themselves,
				 * comes down. */
				bool CanDestroyBlock(const IntVector3& c) override {
					bool earthWall = c.x >= kDigWallX0 && c.x <= kDigWallX1 &&
									 c.y >= kCorridorY0 && c.y <= kCorridorY1 && c.z >= kWallTop &&
									 c.z < kGround;
					return earthWall || laidBlocks.count(CellKey(c)) != 0;
				}

				/** Said for the spade only: a bullet stopped by a wall needs no
				 * explaining, and on the range it would never stop being said. */
				void DestroyRefused(Player& p, IntVector3) override {
					if (!p.IsToolSpade() || clock - lastRefusalHint < 2.5F)
						return;
					lastRefusalHint = clock;
					GetClient().ShowNotice(_Tr("Client", "You can't dig here."));
				}

				/** The targets are the other team's, and stay so: on their side there
				 * would be nothing left to shoot at. */
				bool CanChangeTeam(int) override {
					GetClient().ShowNotice(_Tr("Client", "Teams are fixed on the training ground."));
					return false;
				}

				void PlayerKilled(Player& victim, Player& killer, KillType) override {
					if (!killer.IsLocalPlayer() || victim.IsLocalPlayer())
						return;
					targetsDown++;
					totalTargetsDown++;
				}

				void HitScored(Player& target, HitType type) override {
					if (!InTutorial(Step::Aim))
						return;
					auto p = GetLocalPlayer();
					if (type != HitTypeMelee && p && p->GetWeaponInput().secondary &&
						!p->IsTeammate(target))
						Advance();
				}

				void ReloadStarted() override {
					if (InTutorial(Step::Reload))
						sawReload = true;
				}

				void GrenadeWentOff(const Grenade& g) override {
					if (!InTutorial(Step::Grenade))
						return;
					Vector3 at = g.GetPosition();
					if (at.x >= kPitX0 - 1 && at.x < kPitX1 + 2 && at.y >= kPitY0 - 1 &&
						at.y < kPitY1 + 2 && at.z >= kGround - 1) {
						Advance();
						return;
					}

					float dx = at.x - (kPitX0 + kPitX1 + 1) * 0.5F;
					float dy = at.y - (kPitY0 + kPitY1 + 1) * 0.5F;
					notice = dx * dx + dy * dy < 8.0F * 8.0F
							   ? _Tr("Client", "Close. It has to land in the pit.")
							   : _Tr("Client", "That one missed. It has to land in the red pit.");
				}

				void Pinged(Vector3, const std::string&) override {
					if (InTutorial(Step::Ping))
						Advance();
				}

				bool ChatSent(const std::string&, bool) override {
					if (InTutorial(Step::MenuUse)) {
						Advance();
					} else if (InTutorial(Step::MenuTeammate)) {
						if (LooksAtTeammate())
							Advance();
						else
							notice = _Tr("Client", "Aim at the blue teammate first.");
					}
					return false;
				}

				bool LooksAtTeammate() {
					auto p = GetLocalPlayer();
					auto mate = GetWorld()->GetPlayer(teammateId);
					if (!p || !mate)
						return false;
					Vector3 to = mate->GetEye() - p->GetEye();
					// Their body is as good as their eyes.
					to.z += 0.8F;
					float len = to.GetLength();
					return len > 0.1F && Vector3::Dot(to / len, p->GetFront()) > 0.96F;
				}

				// ── Keys the steps take for themselves ──────────────────────

				bool KeyEvent(const std::string& name, bool down) override {
					auto taken = std::find_if(takenKeys.begin(), takenKeys.end(),
											  [&](const std::string& k) { return SameKey(k, name); });

					if (!down) {
						if (taken == takenKeys.end())
							return false;
						takenKeys.erase(taken);
						return true;
					}

					// A press seen again means its release was lost on the way (the
					// window lost focus): the key is no longer the game's to hold.
					if (taken != takenKeys.end())
						takenKeys.erase(taken);

					if (mode != TrainingMode::Tutorial)
						return false;

					// Seen, never taken: the client pings, or finds nothing to ping.
					if (step == Step::Ping && SameKey(name, cg_keyTeamPing)) {
						pingTriedAt = clock;
						notice.clear();
					}

					// Nothing is asked the moment a step appears: the key that ended
					// the last one may still be on its way down.
					if (stepTime < 0.25F)
						return false;

					if (TakeKey(name)) {
						takenKeys.push_back(name);
						return true;
					}
					return false;
				}

				/** A card that offers two ways: either arrow switches, Enter keeps. */
				template <class Setting> bool TakeSwitch(const std::string& name, Setting& setting) {
					if (IsEnter(name)) {
						Advance();
						return true;
					}
					if (IsLeftArrow(name) || IsRightArrow(name)) {
						setting = static_cast<bool>(setting) ? 0 : 1;
						return true;
					}
					return false;
				}

				bool TakeKey(const std::string& name) {
					switch (step) {
						case Step::LookConfirm: return TakeSwitch(name, cg_invertMouseY);
						case Step::Acceleration: return TakeSwitch(name, cg_mouseAccel);
						case Step::AimMode: return TakeSwitch(name, cg_holdAimDownSight);

						case Step::Speed: {
							if (IsEnter(name)) {
								Advance();
								return true;
							}
							if (!IsLeftArrow(name) && !IsRightArrow(name))
								return false;
							// A tenth at a time, from wherever the player's own value
							// is: nothing is rounded to the grid or capped below what
							// they already had.
							float s = static_cast<float>(cg_mouseSensitivity);
							s += IsRightArrow(name) ? 0.1F : -0.1F;
							s = std::round(Clamp(s, 0.05F, 100.0F) * 100.0F) / 100.0F;
							cg_mouseSensitivity = s;
							return true;
						}

						case Step::MenuKey: return TakeMenuKey(name);

						case Step::Finished:
							if (IsEnter(name)) {
								mode = TrainingMode::Range;
								return true;
							}
							return false;

						default: return false;
					}
				}

				/** A key is proposed, shown back, and only bound once confirmed. */
				bool TakeMenuKey(const std::string& name) {
					if (IsEnter(name)) {
						if (!menuKeyChoice.empty()) {
							cg_keyPieMenu = menuKeyChoice;
						} else if (static_cast<std::string>(cg_keyPieMenu).empty()) {
							notice = _Tr("Client", "Press a key or a mouse button first.");
							return true;
						}
						Advance();
						return true;
					}

					// The wheel turns the menu's rings and cannot hold it open, and a
					// modifier on its own is somebody switching windows.
					if (EqualsIgnoringCase(name, "WheelUp") || EqualsIgnoringCase(name, "WheelDown") ||
						EqualsIgnoringCase(name, "Alt") || EqualsIgnoringCase(name, "Meta"))
						return false;

					// A key that already does something keeps doing it, here and
					// later: it is refused and left to the client.
					if (!SameKey(name, cg_keyPieMenu) && IsBoundWhilePlaying(name)) {
						notice = _Tr("Client", "{0} already does something else. Pick another.",
									 KeyLabel(name));
						return false;
					}

					menuKeyChoice = CanonicalKey(name) == "space" ? std::string("Space") : name;
					notice.clear();
					return true;
				}

				// ── What is on screen ───────────────────────────────────────

				static std::string OnOff(bool on) {
					return on ? _Tr("Client", "ON") : _Tr("Client", "OFF");
				}

				static std::string SwitchLine() {
					return _Tr("Client", "[LEFT ARROW] or [RIGHT ARROW] switches it      [ENTER] keeps it");
				}

				static std::string AimModeLabel() {
					return cg_holdAimDownSight ? _Tr("Client", "hold to aim")
											   : _Tr("Client", "press to aim, press again to stop");
				}

				/** The step's card: a heading and the lines under it. */
				void Describe(Player& p, std::string& heading, std::vector<std::string>& lines) {
					switch (step) {
						case Step::LookUp:
							heading = _Tr("Client", "Look up at the yellow light");
							lines.push_back(_Tr("Client", "Move the mouse the way that feels like up."));
							break;
						case Step::LookDown:
							heading = _Tr("Client", "Now look down at the red mark");
							break;
						case Step::LookConfirm:
							heading = cg_invertMouseY ? _Tr("Client", "Looking up and down: inverted")
													  : _Tr("Client", "Looking up and down: normal");
							lines.push_back(_Tr("Client", "Look around. Does up and down feel right?"));
							lines.push_back(SwitchLine());
							break;
						case Step::TurnBlue:
							heading = _Tr("Client", "Turn to the blue mark on the wall");
							break;
						case Step::TurnOrange:
							heading = _Tr("Client", "Now turn to the orange mark");
							break;
						case Step::Speed:
							heading = _Tr("Client", "Mouse speed: {0}",
										  SpeedLabel(static_cast<float>(cg_mouseSensitivity)));
							lines.push_back(_Tr("Client", "Turn between the two marks. Too slow, or too fast?"));
							lines.push_back(_Tr("Client", "[LEFT ARROW] slower      [RIGHT ARROW] faster      [ENTER] keeps it"));
							break;
						case Step::Acceleration:
							heading = _Tr("Client", "Mouse acceleration: {0}", OnOff(cg_mouseAccel));
							lines.push_back(_Tr("Client", "On, a fast flick turns you further than a slow move of the same length."));
							lines.push_back(_Tr("Client", "Off, the same move always turns you the same amount."));
							lines.push_back(SwitchLine());
							break;
						case Step::Walk:
							heading = _Tr("Client", "Walk to the white line");
							lines.push_back(_Tr("Client", "{0} forward   {1} back   {2} left   {3} right",
												Bracketed(cg_keyMoveForward),
												Bracketed(cg_keyMoveBackward),
												Bracketed(cg_keyMoveLeft),
												Bracketed(cg_keyMoveRight)));
							break;
						case Step::Jump:
							heading = _Tr("Client", "Jump with {0}", Bracketed(cg_keyJump));
							break;
						case Step::Crouch:
							heading = _Tr("Client", "Go through the tunnel");
							lines.push_back(_Tr("Client", "Hold {0} to crouch: it is too low to walk into.",
												Bracketed(cg_keyCrouch)));
							break;
						case Step::Sprint:
							heading = _Tr("Client", "Sprint to the next line");
							lines.push_back(_Tr("Client", "Hold {0} while moving forward.",
												Bracketed(cg_keySprint)));
							break;
						case Step::Dig:
							heading = _Tr("Client", "Dig through the wall of earth");
							lines.push_back(_Tr("Client", "{0} takes the spade.",
												Bracketed(cg_keyToolSpade)));
							lines.push_back(_Tr("Client", "{0} digs one block   {1} digs three",
												Bracketed(cg_keyAttack), Bracketed(cg_keyAltAttack)));
							break;
						case Step::Build:
							heading = _Tr("Client", "Bridge the gap");
							lines.push_back(_Tr("Client", "{0} takes your blocks.",
												Bracketed(cg_keyToolBlock)));
							lines.push_back(_Tr("Client", "{0} places one   hold {1} and release to lay a line",
												Bracketed(cg_keyAttack), Bracketed(cg_keyAltAttack)));
							if (pastGap && gapBlocks < kBridgeBlocks)
								lines.push_back(_Tr("Client", "Go back and lay blocks across the gap."));
							break;
						case Step::Shoot:
							heading = _Tr("Client", "Shoot the green targets: {0} of 3",
										  std::min(targetsDown, 3));
							lines.push_back(_Tr("Client", "{0} takes your weapon   {1} fires",
												Bracketed(cg_keyToolWeapon), Bracketed(cg_keyAttack)));
							break;
						case Step::Reload:
							heading = _Tr("Client", "Reload with {0}", Bracketed(cg_keyReloadWeapon));
							// A full magazine does not reload, and neither does a spade.
							if (!p.IsToolWeapon())
								lines.push_back(_Tr("Client", "Take your weapon with {0} first.",
													Bracketed(cg_keyToolWeapon)));
							else if (!sawReload && p.GetWeapon().IsClipFull())
								lines.push_back(_Tr("Client", "It is full: fire a shot with {0} first.",
													Bracketed(cg_keyAttack)));
							break;
						case Step::AimMode:
							heading = _Tr("Client", "Aiming down the sight: {0}", AimModeLabel());
							lines.push_back(_Tr("Client", "Try it with {0}.", Bracketed(cg_keyAltAttack)));
							lines.push_back(SwitchLine());
							break;
						case Step::Aim:
							heading = _Tr("Client", "Aim down the sight and hit a target");
							lines.push_back(_Tr("Client", "{0} aims   {1} fires",
												Bracketed(cg_keyAltAttack), Bracketed(cg_keyAttack)));
							break;
						case Step::Grenade:
							heading = _Tr("Client", "Throw a grenade into the red pit");
							lines.push_back(_Tr("Client", "{0} takes a grenade.",
												Bracketed(cg_keyToolGrenade)));
							lines.push_back(_Tr("Client", "Hold {0} to pull the pin, release to throw. Do not hold too long.",
												Bracketed(cg_keyAttack)));
							break;
						case Step::Ping:
							heading = _Tr("Client", "Ping a place for your team");
							lines.push_back(_Tr("Client", "Aim at the ground or a wall and press {0}.",
												Bracketed(cg_keyTeamPing)));
							lines.push_back(_Tr("Client", "Your team sees the marker in the world and on the map."));
							break;
						case Step::MenuKey: {
							heading = _Tr("Client", "Choose a button for the quick menu");
							lines.push_back(_Tr("Client", "It sends orders and messages to your team in one move."));
							std::string current = cg_keyPieMenu;
							if (!menuKeyChoice.empty()) {
								lines.push_back(_Tr("Client", "Quick menu on {0}: [ENTER] confirms, or press another.",
													Bracketed(menuKeyChoice)));
							} else {
								lines.push_back(_Tr("Client", "Press the key or mouse button you want."));
								if (!current.empty())
									lines.push_back(_Tr("Client", "[ENTER] keeps {0}", KeyLabel(current)));
							}
							break;
						}
						case Step::MenuUse:
							heading = _Tr("Client", "Open the quick menu");
							lines.push_back(_Tr("Client", "Hold {0}, move the mouse to a slice, and release.",
												Bracketed(cg_keyPieMenu)));
							break;
						case Step::MenuTeammate:
							heading = _Tr("Client", "The menu changes with what you aim at");
							lines.push_back(_Tr("Client", "Aim at the blue teammate and send them something."));
							break;
						case Step::Finished:
							heading = _Tr("Client", "You are ready");
							// Everything the tutorial set, so that none of it is a
							// surprise in the next game.
							lines.push_back(_Tr("Client", "Saved: looking {0}, mouse speed {1}, acceleration {2},",
												cg_invertMouseY ? _Tr("Client", "inverted")
																: _Tr("Client", "normal"),
												SpeedLabel(static_cast<float>(cg_mouseSensitivity)),
												OnOff(cg_mouseAccel)));
							lines.push_back(_Tr("Client", "{0}, quick menu on {1}. Setup changes any of it.",
												AimModeLabel(), Bracketed(cg_keyPieMenu)));
							lines.push_back(_Tr("Client", "This is now a shooting range: stay as long as you like."));
							lines.push_back(_Tr("Client", "[ENTER] closes this card      [ESC] opens the menu to leave"));
							break;
						default: break;
					}

					if (!notice.empty())
						lines.push_back(notice);
				}

				void DrawHud(IRenderer& renderer, FontManager& fonts) override {
					auto p = GetLocalPlayer();
					if (!p || p->IsSpectator())
						return;

					float sw = renderer.ScreenWidth();
					float sh = renderer.ScreenHeight();
					IFont& small = fonts.GetSmallGuiFont();

					const Vector4 white = MakeVector4(1.0F, 1.0F, 1.0F, 1.0F);
					const Vector4 soft = MakeVector4(1.0F, 1.0F, 1.0F, 0.8F);
					const Vector4 shadow = MakeVector4(0.0F, 0.0F, 0.0F, 0.6F);

					if (mode == TrainingMode::Range) {
						std::string s = _Tr("Client", "Shooting range      Targets down: {0}      {1} changes weapon      The light blue pad refills",
											totalTargetsDown, Bracketed(cg_keyLimbo));
						Vector2 size = small.Measure(s);
						small.DrawShadow(s, MakeVector2(std::floor((sw - size.x) * 0.5F), 12.0F),
										 1.0F, soft, shadow);
						return;
					}

					std::string heading;
					std::vector<std::string> lines;
					Describe(*p, heading, lines);

					IFont& big = fonts.GetHeadingFont();
					IFont& body = fonts.GetGuiFont();

					int index = static_cast<int>(step) + 1;
					int count = static_cast<int>(Step::Count);
					std::string progress = _Tr("Client", "Tutorial   {0} / {1}", index, count);

					const float pad = 14.0F;
					const float gap = 4.0F;
					Vector2 progressSize = small.Measure(progress);
					Vector2 headingSize = big.Measure(heading);
					float width = std::max(progressSize.x, headingSize.x);
					float height = progressSize.y + gap + headingSize.y;
					for (const std::string& line : lines) {
						Vector2 size = body.Measure(line);
						width = std::max(width, size.x);
						height += gap + size.y;
					}
					width += pad * 2.0F;
					height += pad * 2.0F;

					float left = std::floor((sw - width) * 0.5F);
					float top = std::floor(sh * 0.12F);

					renderer.SetColorAlphaPremultiplied(MakeVector4(0.0F, 0.0F, 0.0F, 0.55F));
					renderer.DrawImage(nullptr, AABB2(left, top, width, height));
					// A green edge flashes as a step is done.
					if (praiseTime > 0.0F) {
						float a = std::min(1.0F, praiseTime);
						renderer.SetColorAlphaPremultiplied(
						  MakeVector4(0.3F * a, 0.9F * a, 0.4F * a, a));
						renderer.DrawImage(nullptr, AABB2(left, top, width, 3.0F));
					}

					auto centred = [&](IFont& font, const std::string& text, float y,
									   const Vector4& color) {
						Vector2 size = font.Measure(text);
						font.DrawShadow(text, MakeVector2(std::floor((sw - size.x) * 0.5F), y),
										1.0F, color, shadow);
						return size.y;
					};

					float y = top + pad;
					y += centred(small, progress, y, soft) + gap;
					y += centred(big, heading, y, white) + gap;
					for (const std::string& line : lines)
						y += centred(body, line, y, soft) + gap;
				}
			};
		} // namespace

		LocalGameSetup MakeTrainingSetup(TrainingMode mode) {
			LocalGameSetup setup;
			setup.joinTeam = 0;
			setup.weapon = RIFLE_WEAPON;
			setup.fogColor = MakeIntVector3(150, 200, 232);
			setup.respawnDelay = 2;
			setup.announcePlayers = false;
			setup.facing = MakeVector3(1.0F, 0.0F, 0.0F);
			setup.spawn = mode == TrainingMode::Tutorial ? FeetAt(kStartX, kCentreY)
														  : FeetAt(kRangeX0 + 3, kCentreY);
			setup.makePeer = [mode](Client& client, const LocalGameSetup& s) {
				return std::unique_ptr<LocalNetClient>(new TrainingGround(client, s, mode));
			};
			return setup;
		}
	} // namespace client
} // namespace spades
