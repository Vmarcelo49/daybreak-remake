// Internal declarations for every function the app blocks share.
// Generated from the definitions while main.cpp was split; the compiler checks each
// signature against its definition in this same translation unit.

static size_t appendCharacter(xm::Scene& scene, const std::string& spec, const xm::SceneOptions& sopt, const std::string& weaponSpec );
static size_t firstCharacter(const xm::Scene& scene, size_t from);
static xm::Scene loadScene(const Options& o, std::string& error, size_t* enemyBegin );
static void listScene(const xm::Scene& scene);
static glm::mat4 viewProj(const glm::vec3& eye, const glm::vec3& target, float aspect, float radius, float sceneReach, float fovYDegrees = 45.f);
static Mat4 rotationZ(float radians, float scale);
static bool historicalMatchCapture(const App& app);
static void applyWeaponVisibility(App& app);
static float matchAlphaFor(const App& app, bool capturing);
static bool usesUserConfig(const Options& o);
static void loadUserSettings(App& app);
static void applyPersistedDisplay(App& app);
static void flushUserSettings(App& app);
static void pollUserSettings(App& app, double now);
static bool battlePauseAvailable(const App& app);
static int panelController(const App& app, int panel);
static int battlePauseControllers(const App& app, int out[4]);
static bool battlePausePressed(const App& app);
static void suspendCombatSfx(App& app);
static void playPauseCue(App& app);
static void enterBattlePause(App& app, const char* reason);
static void resumeBattle(App& app);
static void leaveBattleTo(App& app, ui::ScreenId next);
#ifdef DAYBREAK_ONLINE
static void endOnlineMatch(App& app);
static void handOffOnlineSeats(App& app);
static void leaveOnlineSelection(App& app, const char* why);
static std::uint32_t onlineSelectionHash(const ui::FrontendState& state);
#endif
static void pinFrontendStage(App& app);
static SDL_AppResult applyPauseChoice(App& app, gameplay::PauseChoice choice);
static SDL_AppResult tickBattlePause(App& app);
static bool drawBattlePauseOverlay(App& app, WGPUCommandEncoder encoder, WGPUTextureView view, uint32_t width, uint32_t height, WGPUTextureFormat format);
static void driveSyntheticLocalPads(App& app);
static bool buildTrianglePipeline(App& app);
static bool initTriangle(App& app);
static bool loadBgmTrack(const std::string& oggPath, fnd::audio::Sdl3Engine& engine, fnd::audio::DecodedOgg& decoded, fnd::audio::LoopPlayer& loop, std::string& error);
static void placeVersusFighters(App& app, const glm::vec3& p1, const glm::vec3& p2);
static fnd::audio::SfxHandle loadSoundAsset(fnd::audio::Sdl3Engine& engine, const std::string& path);
static void setupCombatVoices(App& app);
static bool initVersus(App& app);
static std::unique_ptr<gameplay::WeaponDefinition> loadItemDefinition(int itemId);
static bool loadWeaponDefinition(App& app, int fighter, int itemId, std::string& error);
static std::string charDirForSpec(const std::string& spec);
static bool readItemMesh(int itemId, std::string& mesh);
static bool resolveFighterWeapon(const std::string& charDir, const std::string& explicitSpec, std::string& meshSpec, int& itemId);
static int attachItemProps(xm::Scene& scene, const gameplay::WeaponDefinition& item, size_t ownerRig);
static void attachFighterWeapon(xm::Scene& scene, const std::string& label, const std::string& charSpec, const std::string& weaponSpec, size_t ownerRig);
static void splitRigDir(const std::string& rigSource, std::string& parent, std::string& base);
static std::string movesPathForRig(const std::string& rigSource);
static std::string movesPathForSlot(const std::string& rigSource, int slot);
static bool loadCharacterMoves(App& app, int fighter, const std::string& rigSource, int slot, int expectedId, bool hard, std::string& error);
static bool loadBulletParameter(int row, const gameplay::WeaponDefinition& weapon, std::unique_ptr<gameplay::BulletParameter>& out);
static bool startCoreBattle(App& app, const MatchSetup& config);
static bool initMatch(App& app);
static glm::vec3 matchRenderPosition(const App& app, int fighter);
static glm::mat4 matchRenderMatrix(const App& app, int fighter);
static void buildMatchRoster(App& app);
static bool seatCpuDriven(const App& app, const ui::Participant& p);
static int hudEntryFighter(const App& app, int entry);
static void projectViewHud(const App& app, const float viewProj[16], float width, float height, ui::HudState& hud);
static void buildFrameViews(App& app, uint32_t width, uint32_t height, std::vector<FrameView>& out);
static void placeAttachedProp(App& app, size_t index, size_t rig, int hand);
static bool timeStopNegative(const App& app);
static void placeMatchFighters(App& app);
static int addFxCard(App& app, const std::string& path);
static void buildFxAssets(App& app);
static void bindShotModels(App& app);
static void bindAnimationMaterials(App& app);
static void updateFxCards(App& app, game::EffectEventQueue& q, uint64_t& events, float dt);
static bool spawnEffect(App& app, game::EffectEventQueue& queue, int effectId, const glm::vec3& at, const glm::vec3& direction );
static void placeFxCards(App& app);
static void printFxSummary(const App& app);
static void sampleHudFill(gameplay::HudFighterValues& out, const game::FighterView& f, const fnd::input::PlayerState* input);
static void stopCombatAudio(App& app);
static void reportCombatAudio(App& app);
static void updateMatchViews(App& app, const fnd::input::PlayerState* inputs[4], double dt);
static void tickResultScene(App& app, double dt);
static void tickMatch(App& app, double dt);
static SDL_AppResult applyFrontendInput(App& state, const ui::ScreenInput& in);
static SDL_AppResult appEvent(App* app, SDL_Event* event);
static void traceMatch(App& app);
static void fillMatchCubes(App& app);
static game::GameHudValues timelineHud(uint64_t frame, uint64_t frames);
static void tickVersus(App& app, uint64_t frame);
static std::string installUnusableMessage(const std::string& dir, const char* source);
static bool openInstallOrReport(const std::string& dir, const char* source, std::string& error);
static void rememberInstallDir(App& app, const std::string& dir);
static bool initScene(App& app);
static void writePpm(const std::string& path, const std::vector<uint8_t>& rgba, int w, int h);
static void maybeDumpShadowMap(App& app);
static void reportShadows(const render::Stats& st);
static void reportCoverage(const std::vector<uint8_t>& rgba, int w, int h);
static void report(App& app);
static void teardown(App& app);
static void advanceAnimation(App& app, double delta);
static bool runAudioTest(App& app);
static bool runInputTest(App& app);
static void playFrontendMusic(App& app, ui::ScreenId id);
static void playMenuTrack(App& app, const char* path);
static void requestWebMatchGroup(const std::string& stageDir, const std::vector<std::string>& slots, const std::vector<int>& weaponIds);
#if defined(__EMSCRIPTEN__)
static bool requestWebStandaloneGroup(App& app);
#endif
static bool enterFrontendBattle(App& app);
static bool initScreens(App& app);
static bool hasAsset(const Options& o);
static void splitSuffix(const std::string& spec, std::string& path, int& value);
static void usage();
static bool parseNprColour(const std::string& text, glm::vec3& out);
static bool parseNprSpec(const std::string& spec, render::Appearance& a, std::string& error);
static bool parseArgs(int argc, char** argv, Options& o, std::string& error);
static bool verificationRun(const Options& o);
#if !defined(__EMSCRIPTEN__)
// The update check's frame-loop seams (main.cpp defines them; frame_loop.inc runs
// before them in the translation unit).
static void pollUpdateCheck(App& app);
static void stopUpdateCheck(App& app);
#endif
// --menu-script's per-frame driver (defined in main.cpp, used by frame_loop.inc).
static void applyMenuScript(App& app, ui::ScreenInput& in);
static bool resolveBootOpening(const Options& o);
