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

DEFINE_SPADES_SETTING(cg_tutorialDone, "0");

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

			/** A binding as the player would say it. */
			std::string KeyLabel(const std::string& key) {
				if (key.empty())
					return _Tr("Client", "unbound");
				if (key == " " || EqualsIgnoringCase(key, "space"))
					return "SPACE";
				if (EqualsIgnoringCase(key, "LeftMouseButton"))
					return _Tr("Client", "LEFT CLICK");
				if (EqualsIgnoringCase(key, "RightMouseButton"))
					return _Tr("Client", "RIGHT CLICK");
				if (EqualsIgnoringCase(key, "MiddleMouseButton"))
					return _Tr("Client", "MIDDLE CLICK");
				return ToUpperCase(key);
			}

			bool SameKey(const std::string& a, const std::string& b) {
				auto norm = [](const std::string& k) {
					return k == " " ? std::string("space") : k;
				};
				return !a.empty() && !b.empty() && EqualsIgnoringCase(norm(a), norm(b));
			}

			// ── The game ────────────────────────────────────────────────────

			class TrainingGround final : public LocalNetClient {
				enum class Step {
					LookUp,
					LookDown,
					LookConfirm,
					TurnBlue,
					TurnOrange,
					SpeedConfirm,
					Walk,
					Jump,
					Crouch,
					Sprint,
					Dig,
					Build,
					Shoot,
					Reload,
					Aim,
					Grenade,
					Ping,
					MenuKey,
					MenuUse,
					MenuTeammate,
					Finished,
					Count
				};

				TrainingMode mode;
				Step step = Step::LookUp;
				/** Seconds spent on the current step. */
				float stepTime = 0.0F;
				/** Seconds the step's condition has held, for those that must hold. */
				float heldTime = 0.0F;
				/** Seconds the last step's praise stays up. */
				float praiseTime = 0.0F;
				float sinceRestock = 100.0F;
				float clock = 0.0F;
				float lastRefusalHint = -100.0F;

				// What the current step has seen so far.
				float rawLookY = 0.0F;
				bool lookDecided = false;
				bool sawJump = false;
				bool sawSprint = false;
				bool aiming = false;
				int blocksPlaced = 0;
				int targetsDown = 0;
				std::string notice;
				// A key the game took as it went down is taken as it comes up too.
				std::string heldKey;

				// The blocks the player has laid, which are theirs to take away again.
				std::unordered_set<uint32_t> laidBlocks;

				std::vector<int> targetIds;
				int movingTargetId = -1;
				int teammateId = -1;
				int totalTargetsDown = 0;

			public:
				TrainingGround(Client& c, const LocalGameSetup& s, TrainingMode m)
					: LocalNetClient(c, s), mode(m) {}

			protected:
				Handle<GameMap> LoadMap() override { return BuildTrainingMap(); }

				void GameStarted() override {
					const Vector3 back = MakeVector3(-1.0F, 0.0F, 0.0F);
					int n = 1;
					for (const TargetSpot& t : kTargets) {
						targetIds.push_back(AddDummy(1, FeetAt(t.x, t.y), back,
													 _Tr("Client", "Target {0}", n++)));
					}
					movingTargetId = AddDummy(1, FeetAt(kMovingTargetX, kCentreY), back,
											  _Tr("Client", "Runner"));
					teammateId = AddDummy(0, FeetAt(kTeammate.x, kTeammate.y),
										  MakeVector3(0.0F, 1.0F, 0.0F),
										  _Tr("Client", "Teammate"));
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
					blocksPlaced = 0;
					targetsDown = 0;
					notice.clear();

					// Dying sends the player back to the step they were on, not to
					// the start.
					switch (step) {
						case Step::Sprint: SetSpawn(FeetAt(kTunnelX1 + 3, kCentreY)); break;
						case Step::Dig: SetSpawn(FeetAt(kSprintLineX + 2, kCentreY)); break;
						case Step::Build: SetSpawn(FeetAt(kDigWallX1 + 4, kCentreY)); break;
						case Step::Shoot: SetSpawn(FeetAt(kRangeX0 + 3, kCentreY)); break;
						case Step::Finished:
							cg_tutorialDone = 1;
							break;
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
							if (blocksPlaced > 0 && pos.x >= kGapX1 + 2)
								Advance();
							break;
						case Step::Shoot:
							if (targetsDown >= 3)
								Advance();
							break;
						case Step::Finished:
							// The last card stays a while, then leaves the range to
							// the player.
							if (stepTime > 12.0F)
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

				void MouseMoved(float, float dy) override {
					if (mode != TrainingMode::Tutorial || step != Step::LookUp || lookDecided)
						return;

					// Asked to look up, the player moves the mouse the way that means
					// "up" to them. Pulling it back is how a pilot does it: that
					// player wants the axis inverted.
					rawLookY += dy;
					if (std::abs(rawLookY) < 120.0F)
						return;

					lookDecided = true;
					bool pulledBack = rawLookY > 0.0F;
					if (pulledBack != static_cast<bool>(cg_invertMouseY))
						cg_invertMouseY = pulledBack ? 1 : 0;
				}

				void PlayerInputChanged(PlayerInput input) override {
					sawJump = sawJump || input.jump;
					sawSprint = sawSprint || input.sprint;
				}

				void WeaponInputChanged(WeaponInput input) override { aiming = input.secondary; }

				static uint32_t CellKey(const IntVector3& c) {
					return static_cast<uint32_t>(c.x) | static_cast<uint32_t>(c.y) << 10 |
						   static_cast<uint32_t>(c.z) << 20;
				}

				void BlocksChanged(const std::vector<IntVector3>& cells, bool created) override {
					if (created)
						blocksPlaced += static_cast<int>(cells.size());
					for (const IntVector3& c : cells) {
						if (created)
							laidBlocks.insert(CellKey(c));
						else
							laidBlocks.erase(CellKey(c));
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

				void Pinged(Vector3, const std::string&) override {
					if (mode == TrainingMode::Tutorial && step == Step::Ping)
						Advance();
				}

				void PlayerKilled(Player& victim, Player& killer, KillType) override {
					if (!killer.IsLocalPlayer() || victim.IsLocalPlayer())
						return;
					targetsDown++;
					totalTargetsDown++;
				}

				void HitScored(Player& target, HitType type) override {
					if (mode != TrainingMode::Tutorial || step != Step::Aim)
						return;
					auto p = GetLocalPlayer();
					if (type != HitTypeMelee && p && p->GetWeaponInput().secondary &&
						!p->IsTeammate(target))
						Advance();
				}

				void ReloadStarted() override {
					if (mode == TrainingMode::Tutorial && step == Step::Reload)
						Advance();
				}

				void GrenadeWentOff(const Grenade& g) override {
					if (mode != TrainingMode::Tutorial || step != Step::Grenade)
						return;
					Vector3 at = g.GetPosition();
					if (at.x >= kPitX0 - 1 && at.x < kPitX1 + 2 && at.y >= kPitY0 - 1 &&
						at.y < kPitY1 + 2 && at.z >= kGround - 1)
						Advance();
					else
						notice = _Tr("Client", "Close. Try again: it has to land in the pit.");
				}

				bool ChatSent(const std::string&, bool) override {
					if (mode != TrainingMode::Tutorial)
						return false;

					if (step == Step::MenuUse) {
						Advance();
					} else if (step == Step::MenuTeammate) {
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
					if (!down) {
						if (!heldKey.empty() && SameKey(heldKey, name)) {
							heldKey.clear();
							return true;
						}
						return false;
					}

					if (mode != TrainingMode::Tutorial)
						return false;

					// Nothing is asked the moment a step appears: the key that ended
					// the last one may still be on its way down.
					if (stepTime < 0.25F)
						return false;

					if (TakeKey(name)) {
						heldKey = name;
						return true;
					}
					return false;
				}

				bool TakeKey(const std::string& name) {
					bool enter = EqualsIgnoringCase(name, "Enter");

					switch (step) {
						case Step::LookConfirm:
							if (enter) {
								Advance();
								return true;
							}
							if (EqualsIgnoringCase(name, "i")) {
								cg_invertMouseY = cg_invertMouseY ? 0 : 1;
								return true;
							}
							return false;

						case Step::SpeedConfirm: {
							if (enter) {
								Advance();
								return true;
							}
							bool slower = EqualsIgnoringCase(name, "Left");
							bool faster = EqualsIgnoringCase(name, "Right");
							if (slower || faster) {
								float s = static_cast<float>(cg_mouseSensitivity);
								s += faster ? 0.1F : -0.1F;
								// Kept to one decimal, as the setup screen shows it.
								s = std::round(Clamp(s, 0.1F, 10.0F) * 10.0F) / 10.0F;
								cg_mouseSensitivity = s;
								return true;
							}
							if (EqualsIgnoringCase(name, "a")) {
								cg_mouseAccel = cg_mouseAccel ? 0 : 1;
								return true;
							}
							return false;
						}

						case Step::Aim:
							if (EqualsIgnoringCase(name, "h")) {
								cg_holdAimDownSight = cg_holdAimDownSight ? 0 : 1;
								return true;
							}
							return false;

						case Step::MenuKey: return TakeMenuKey(name, enter);

						case Step::Finished:
							if (enter) {
								mode = TrainingMode::Range;
								return true;
							}
							return false;

						default: return false;
					}
				}

				bool TakeMenuKey(const std::string& name, bool enter) {
					if (enter) {
						Advance();
						return true;
					}
					// The wheel turns the menu's rings and cannot hold it open.
					if (EqualsIgnoringCase(name, "WheelUp") || EqualsIgnoringCase(name, "WheelDown"))
						return false;

					struct Taken {
						std::string key;
						std::string what;
					};
					const Taken taken[] = {
					  {cg_keyAttack, _Tr("Client", "attacking")},
					  {cg_keyAltAttack, _Tr("Client", "aiming")},
					  {cg_keyMoveForward, _Tr("Client", "moving")},
					  {cg_keyMoveBackward, _Tr("Client", "moving")},
					  {cg_keyMoveLeft, _Tr("Client", "moving")},
					  {cg_keyMoveRight, _Tr("Client", "moving")},
					  {cg_keyJump, _Tr("Client", "jumping")},
					  {cg_keyCrouch, _Tr("Client", "crouching")},
					  {cg_keySprint, _Tr("Client", "sprinting")},
					  {cg_keyReloadWeapon, _Tr("Client", "reloading")},
					  {cg_keyToolSpade, _Tr("Client", "the spade")},
					  {cg_keyToolBlock, _Tr("Client", "the blocks")},
					  {cg_keyToolWeapon, _Tr("Client", "the weapon")},
					  {cg_keyToolGrenade, _Tr("Client", "the grenade")},
					};
					for (const Taken& t : taken) {
						if (SameKey(t.key, name)) {
							notice = _Tr("Client", "{0} is already used for {1}. Pick another.",
										 KeyLabel(name), t.what);
							return true;
						}
					}

					cg_keyPieMenu = name == " " ? std::string("Space") : name;
					Advance();
					return true;
				}

				// ── What is on screen ───────────────────────────────────────

				static std::string OnOff(bool on) {
					return on ? _Tr("Client", "ON") : _Tr("Client", "OFF");
				}

				/** The step's card: a heading and the lines under it. */
				void Describe(std::string& heading, std::vector<std::string>& lines) {
					auto key = [](const std::string& k) { return "[" + KeyLabel(k) + "]"; };

					switch (step) {
						case Step::LookUp:
							heading = _Tr("Client", "Look up at the yellow light");
							lines.push_back(_Tr("Client", "Move the mouse the way that feels like up."));
							break;
						case Step::LookDown:
							heading = _Tr("Client", "Now look down at the red mark");
							break;
						case Step::LookConfirm:
							heading = cg_invertMouseY ? _Tr("Client", "Looking is set to: inverted")
													  : _Tr("Client", "Looking is set to: normal");
							lines.push_back(_Tr("Client", "Look around. Does up and down feel right?"));
							lines.push_back(_Tr("Client", "[ENTER] Yes      [I] Switch it"));
							break;
						case Step::TurnBlue:
							heading = _Tr("Client", "Turn to the blue mark on the wall");
							break;
						case Step::TurnOrange:
							heading = _Tr("Client", "Now turn to the orange mark");
							break;
						case Step::SpeedConfirm: {
							char buf[16];
							std::snprintf(buf, sizeof(buf), "%.1f",
										  static_cast<float>(cg_mouseSensitivity));
							heading = _Tr("Client", "Mouse speed: {0}", std::string(buf));
							lines.push_back(_Tr("Client", "[LEFT] Slower      [RIGHT] Faster"));
							lines.push_back(_Tr("Client", "[A] Mouse acceleration: {0}",
												OnOff(cg_mouseAccel)));
							lines.push_back(_Tr("Client", "Turn between the marks until it feels right, then [ENTER]"));
							break;
						}
						case Step::Walk:
							heading = _Tr("Client", "Walk to the white line");
							lines.push_back(_Tr("Client", "{0} forward   {1} back   {2} left   {3} right",
												key(cg_keyMoveForward), key(cg_keyMoveBackward),
												key(cg_keyMoveLeft), key(cg_keyMoveRight)));
							break;
						case Step::Jump:
							heading = _Tr("Client", "Jump with {0}", key(cg_keyJump));
							break;
						case Step::Crouch:
							heading = _Tr("Client", "Go through the tunnel");
							lines.push_back(_Tr("Client", "Hold {0} to crouch: it is too low to walk into.",
												key(cg_keyCrouch)));
							break;
						case Step::Sprint:
							heading = _Tr("Client", "Sprint to the next line");
							lines.push_back(_Tr("Client", "Hold {0} while moving forward.",
												key(cg_keySprint)));
							break;
						case Step::Dig:
							heading = _Tr("Client", "Dig through the wall");
							lines.push_back(_Tr("Client", "{0} takes the spade.", key(cg_keyToolSpade)));
							lines.push_back(_Tr("Client", "{0} digs one block   {1} digs three",
												key(cg_keyAttack), key(cg_keyAltAttack)));
							break;
						case Step::Build:
							heading = _Tr("Client", "Bridge the gap");
							lines.push_back(_Tr("Client", "{0} takes your blocks.", key(cg_keyToolBlock)));
							lines.push_back(_Tr("Client", "{0} places one   hold {1} and release to lay a line",
												key(cg_keyAttack), key(cg_keyAltAttack)));
							break;
						case Step::Shoot:
							heading = _Tr("Client", "Shoot the green targets: {0} of 3",
										  std::min(targetsDown, 3));
							lines.push_back(_Tr("Client", "{0} takes your weapon   {1} fires",
												key(cg_keyToolWeapon), key(cg_keyAttack)));
							break;
						case Step::Reload:
							heading = _Tr("Client", "Reload with {0}", key(cg_keyReloadWeapon));
							break;
						case Step::Aim:
							heading = _Tr("Client", "Aim down the sight and hit a target");
							lines.push_back(cg_holdAimDownSight
											  ? _Tr("Client", "Hold {0} to aim.", key(cg_keyAltAttack))
											  : _Tr("Client", "Press {0} to aim, and again to stop.",
													key(cg_keyAltAttack)));
							lines.push_back(_Tr("Client", "[H] Switch between hold and press"));
							break;
						case Step::Grenade:
							heading = _Tr("Client", "Throw a grenade into the red pit");
							lines.push_back(_Tr("Client", "{0} takes a grenade.", key(cg_keyToolGrenade)));
							lines.push_back(_Tr("Client", "Hold {0} to pull the pin, release to throw. Do not hold too long.",
												key(cg_keyAttack)));
							break;
						case Step::Ping:
							heading = _Tr("Client", "Ping a place for your team");
							lines.push_back(_Tr("Client", "Aim anywhere and press {0}.",
												key(cg_keyTeamPing)));
							lines.push_back(_Tr("Client", "Your team sees the marker in the world and on the map."));
							break;
						case Step::MenuKey:
							heading = _Tr("Client", "Choose a button for the quick menu");
							lines.push_back(_Tr("Client", "It sends orders and messages to your team in one move."));
							lines.push_back(_Tr("Client", "Press the key or mouse button you want."));
							lines.push_back(_Tr("Client", "[ENTER] Keep {0}", KeyLabel(cg_keyPieMenu)));
							break;
						case Step::MenuUse:
							heading = _Tr("Client", "Open the quick menu");
							lines.push_back(_Tr("Client", "Hold {0}, move the mouse to a slice, and release.",
												key(cg_keyPieMenu)));
							break;
						case Step::MenuTeammate:
							heading = _Tr("Client", "The menu changes with what you aim at");
							lines.push_back(_Tr("Client", "Aim at the blue teammate and send them something."));
							break;
						case Step::Finished:
							heading = _Tr("Client", "You are ready");
							lines.push_back(_Tr("Client", "This is now a shooting range: stay as long as you like."));
							lines.push_back(_Tr("Client", "The light blue pad refills everything."));
							lines.push_back(_Tr("Client", "[ESC] opens the menu to leave."));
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
						std::string s = _Tr("Client", "Shooting range   Targets down: {0}",
											totalTargetsDown);
						Vector2 size = small.Measure(s);
						small.DrawShadow(s, MakeVector2((sw - size.x) * 0.5F, 12.0F), 1.0F, soft,
										 shadow);
						return;
					}

					std::string heading;
					std::vector<std::string> lines;
					Describe(heading, lines);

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
