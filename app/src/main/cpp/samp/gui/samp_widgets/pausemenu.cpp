#include <math.h>

#include "../gui.h"
#include "../../main.h"
#include "../../settings.h"
#include "../../game/game.h"
#include "../../game/Textures/TextureDatabaseRuntime.h"
#include "../../net/netgame.h"
#include "../../util/CUtil.h"
#include "../../java/jniutil.h"

extern UI* pUI;
extern CGame* pGame;
extern CNetGame* pNetGame;
extern CJavaWrapper* pJavaWrapper;
extern CSettings* pSettings;

/* shortcut: app version is duplicated from app/build.gradle, bump both together */
#define SRP_MOBILE_VERSION "1.0.23"

#define ROW_COUNT 4
#define SETTINGS_ROW_COUNT 6
#define MAP_TILES 12
#define MAP_TILE_TOTAL (MAP_TILES * MAP_TILES)
#define MAP_ZOOM_MIN 1.0f
#define MAP_ZOOM_MAX 6.0f
#define MAP_ZOOM_STEP 1.6f

enum eHomeRow { HOME_RESUME, HOME_MAP, HOME_SETTINGS, HOME_QUIT };
enum eSettingsRow { SET_FPS, SET_KEYBOARD, SET_VOICE, SET_MUSIC, SET_EFFECTS, SET_BACK };

enum eMapButton { MAP_BTN_NONE, MAP_BTN_IN, MAP_BTN_OUT, MAP_BTN_BACK };

/* The big map is the engine's own radar tiles: radar00..radar143, exactly the
   sprites the front end map (Menu_MapRender -> CRadar::DrawRadarSectionMap)
   draws in its own 12x12 loop. CRadar::RequestMapSection resolves them with a
   name-only TextureDatabaseRuntime::GetTexture call, so CUtil::GetTexture is
   tried first and a few dictionary names follow as fallback. CUtil is null
   safe: a missing database or sprite simply returns null. */
static RwTexture* s_mapTiles[MAP_TILE_TOTAL];
static bool s_bMapTried = false;
static bool s_bMapReady = false;

static const char* s_mapDbs[] = { "radar", "gta3", "gta_int", "txd", "mobile", "menu" };
#define MAP_DB_COUNT ((int)(sizeof(s_mapDbs) / sizeof(s_mapDbs[0])))

/* TextureDatabaseRuntime::GetTexture walks every dictionary the engine already
   has registered, so asking it first usually hits without opening anything.
   The name list then covers data packs where the tiles sit in a dictionary the
   client has to register itself. CUtil is null safe throughout. */
static RwTexture* LoadMapTile(const char* name)
{
	RwTexture* tex = CUtil::GetTexture(name);
	if (tex) return tex;

	for (int d = 0; d < MAP_DB_COUNT; d++)
	{
		tex = CUtil::LoadTextureFromDB(s_mapDbs[d], name);
		if (tex) return tex;
	}

	return nullptr;
}

/* Single lookup used for both the probe and the grid. */
static void LoadMapTiles()
{
	if (s_bMapTried) return;
	s_bMapTried = true;

	/* The client opens mobile/txd/gta3/gta_int/cutscene/player/menu at start and
	   never the radar dictionary, so when radar00 is not visible anywhere it is
	   opened here once. DF_Default lets the engine pick the format this device
	   can actually decode; a data pack without the file simply returns null. */
	s_mapTiles[0] = LoadMapTile("radar00");
	if (!s_mapTiles[0])
	{
		TextureDatabaseRuntime* radar =
			TextureDatabaseRuntime::Load("radar", false, TextureDatabaseFormat::DF_Default);

		if (radar)
		{
			TextureDatabaseRuntime::Register(radar);
			s_mapTiles[0] = LoadMapTile("radar00");
		}
	}

	int loaded = (s_mapTiles[0] && s_mapTiles[0]->raster) ? 1 : 0;
	char name[16];

	for (int i = 1; i < MAP_TILE_TOTAL; i++)
	{
		snprintf(name, sizeof(name), "radar%02d", i);

		s_mapTiles[i] = LoadMapTile(name);
		if (s_mapTiles[i] && s_mapTiles[i]->raster) loaded++;
	}

	/* a handful of sections are open ocean and ship without a sprite, so a
	   perfect 144/144 is not expected; most of the grid means we have the map */
	s_bMapReady = loaded >= (MAP_TILE_TOTAL * 3) / 4;
	FLog("PauseMenu: radar tiles %d/%d", loaded, MAP_TILE_TOTAL);
}

/* Player position as a 0..1 point on the 6000x6000 map square
   (same mapping the engine uses for its radar tiles). */
static bool PlayerMapPoint(ImVec2& out)
{
	if (!pNetGame) return false;

	CPlayerPool* pool = pNetGame->GetPlayerPool();
	if (!pool) return false;

	CLocalPlayer* local = pool->GetLocalPlayer();
	if (!local) return false;

	CPlayerPed* ped = local->GetPlayerPed();
	if (!ped || !ped->m_pPed) return false;

	CVector pos = ped->m_pPed->GetPosition();
	out.x = (pos.x + 3000.0f) / 6000.0f;
	out.y = (3000.0f - pos.y) / 6000.0f;
	return out.x >= 0.0f && out.x <= 1.0f && out.y >= 0.0f && out.y <= 1.0f;
}

static bool PointInRect(const ImVec2& p, const ImVec2& a, const ImVec2& size)
{
	return p.x >= a.x && p.x < a.x + size.x && p.y >= a.y && p.y < a.y + size.y;
}

static float FingerDistance(const ImVec2& a, const ImVec2& b)
{
	float dx = a.x - b.x;
	float dy = a.y - b.y;
	return sqrtf(dx * dx + dy * dy);
}

/* The launcher rewrites SAMP/settings.ini from its own preferences on every
   start, so the toggles changed in game are stored in their own file, which
   CSettings applies on top of settings.ini. */
static void SaveSettingsOverride()
{
	char path[0x100];
	snprintf(path, sizeof(path), "%sSAMP/ingame.ini", g_pszStorage);

	FILE* fp = fopen(path, "w");
	if (!fp) return;

	/* INIReader needs the section header, otherwise it reads nothing back */
	fprintf(fp, "[gui]\n");
	fprintf(fp, "fps=%d\n", pSettings->Get().iFPSCounter ? 1 : 0);
	fprintf(fp, "androidkeyboard=%d\n", pSettings->Get().iAndroidKeyboard ? 1 : 0);
	fprintf(fp, "VoiceChatEnable=%d\n", pSettings->Get().bVoiceChatEnable ? 1 : 0);
	fprintf(fp, "musicvolume=%d\n", pSettings->Get().iMusicVolume);
	fprintf(fp, "effectsvolume=%d\n", pSettings->Get().iEffectsVolume);
	fclose(fp);
}

/* Two volume knobs that reach a real mixer on this client:
   - the radio/audio streams the server starts are played by BASS, whose global
     stream volume BASS_CONFIG_GVOL_STREAM is 0..10000
   - game sound effects run through CAEAudioHardware, where
     RescaleChannelVolumes folds the effects master (+0x1f4) and fader (+0x1fc)
     into every channel volume, so writing the level into the fader is enough
     and needs no hook. Both are plain floats, 1.0 when the engine starts.
     The music pair (+0x1f0/+0x1f8) is left alone: this client disables the
     radio track manager, so it would only fight the engine's own mix. */
void PauseMenu::applyAudio()
{
	BASS_SetConfig(BASS_CONFIG_GVOL_STREAM, pSettings->Get().iMusicVolume * 100);

	float* hardware = (float*)(g_libGTASA + (VER_x32 ? 0x942ED0 : 0xBA9640));
	hardware[0x1fc / 4] = pSettings->Get().iEffectsVolume / 100.0f;
}

PauseMenu::PauseMenu()
{
	m_page = PAGE_HOME;
	m_iPressedRow = -1;

	m_mapCenter = ImVec2(0.5f, 0.5f);
	m_mapZoom = MAP_ZOOM_MIN;
	m_mapLast = ImVec2(0.0f, 0.0f);
	m_mapMoved = false;

	m_mapFinger[0] = ImVec2(0.0f, 0.0f);
	m_mapFinger[1] = ImVec2(0.0f, 0.0f);
	m_mapDown[0] = false;
	m_mapDown[1] = false;
	m_mapButton[0] = MAP_BTN_NONE;
	m_mapButton[1] = MAP_BTN_NONE;
	m_mapDragSlot = -1;
	m_mapPinch = 0.0f;
}

ImVec2 PauseMenu::panelPos()
{
	return absolutePosition() + ImVec2(pUI->ScaleX(64.0f), pUI->ScaleY(72.0f));
}

ImVec2 PauseMenu::panelSize()
{
	return ImVec2(pUI->ScaleX(600.0f), size().y - pUI->ScaleY(144.0f));
}

/* rows share the space between the header and the footer, so a page with more
   rows still fits a phone screen without hand-tuned constants */
ImVec2 PauseMenu::rowSize()
{
	float area = panelSize().y - pUI->ScaleY(300.0f) - pUI->ScaleY(96.0f);
	float height = area / (float)pageRowCount() - pUI->ScaleY(14.0f);

	if (height > pUI->ScaleY(104.0f)) height = pUI->ScaleY(104.0f);

	return ImVec2(panelSize().x - pUI->ScaleX(72.0f), height);
}

ImVec2 PauseMenu::rowPos(int index)
{
	float area = panelSize().y - pUI->ScaleY(300.0f) - pUI->ScaleY(96.0f);
	float step = area / (float)pageRowCount();

	return panelPos() + ImVec2(pUI->ScaleX(36.0f), pUI->ScaleY(300.0f) + step * index);
}

int PauseMenu::pageRowCount()
{
	return m_page == PAGE_SETTINGS ? SETTINGS_ROW_COUNT : ROW_COUNT;
}

int PauseMenu::hitTest(const ImVec2& pos, int rows)
{
	for (int i = 0; i < rows; i++)
	{
		if (PointInRect(pos, rowPos(i), rowSize())) return i;
	}
	return -1;
}

void PauseMenu::open()
{
	m_page = PAGE_HOME;
	m_iPressedRow = -1;
	setVisible(true);

	/* the engine may have restarted its audio service since the last check */
	applyAudio();
}

void PauseMenu::close()
{
	m_page = PAGE_HOME;
	m_iPressedRow = -1;
	setVisible(false);
}

void PauseMenu::toggle()
{
	if (visible()) close();
	else open();
}

void PauseMenu::openPage(Page page)
{
	m_page = page;
	m_iPressedRow = -1;

	if (page != PAGE_MAP) return;

	if (!s_bMapTried) LoadMapTiles();

	/* the front end map opens on the player, so do the same */
	ImVec2 me;
	m_mapCenter = PlayerMapPoint(me) ? me : ImVec2(0.5f, 0.5f);
	m_mapZoom = MAP_ZOOM_MIN;
	m_mapMoved = false;
	m_mapDown[0] = false;
	m_mapDown[1] = false;
	m_mapButton[0] = MAP_BTN_NONE;
	m_mapButton[1] = MAP_BTN_NONE;
	m_mapDragSlot = -1;
	m_mapPinch = 0.0f;
	clampMapCenter();
}

void PauseMenu::activate(int row, const ImVec2& pos)
{
	if (m_page == PAGE_SETTINGS)
	{
		switch (row)
		{
		case SET_FPS:
			pSettings->Get().iFPSCounter = !pSettings->Get().iFPSCounter;
			break;
		case SET_KEYBOARD:
			pSettings->Get().iAndroidKeyboard = !pSettings->Get().iAndroidKeyboard;
			break;
		case SET_VOICE:
			pSettings->Get().bVoiceChatEnable = !pSettings->Get().bVoiceChatEnable;
			break;
		case SET_MUSIC:
		case SET_EFFECTS:
		{
			/* the row is the slider: where the finger lands on the track is
			   the new level, the same way the audio bar works in the game */
			ImVec2 rp = rowPos(row);
			float width = rowSize().x - pUI->ScaleX(56.0f);
			float value = (pos.x - rp.x - pUI->ScaleX(28.0f)) / width;

			if (value < 0.0f) value = 0.0f;
			if (value > 1.0f) value = 1.0f;

			int percent = (int)(value * 100.0f + 0.5f);

			if (row == SET_MUSIC) pSettings->Get().iMusicVolume = percent;
			else pSettings->Get().iEffectsVolume = percent;

			applyAudio();
			break;
		}
		default:
			m_page = PAGE_HOME;
			return;
		}

		SaveSettingsOverride();
		return;
	}

	switch (row)
	{
	case HOME_MAP:
		openPage(PAGE_MAP);
		return;

	case HOME_SETTINGS:
		openPage(PAGE_SETTINGS);
		return;

	case HOME_QUIT:
		/* quit: same teardown order as MainMenuScreen::OnExit */
		close();
		if (pNetGame && pNetGame->GetRakClient())
			pNetGame->GetRakClient()->Disconnect(0);
		if (pGame) pGame->bIsGameExiting = true;
		if (pJavaWrapper) pJavaWrapper->exitGame();
		return;

	default:
		close();
		return;
	}
}

void PauseMenu::mapRect(ImVec2& origin, float& side)
{
	ImVec2 screen = size();

	side = screen.x < screen.y ? screen.x : screen.y;
	side *= 0.84f;
	origin = ImVec2((screen.x - side) * 0.5f, (screen.y - side) * 0.5f);
}

void PauseMenu::mapZoomButtons(ImVec2& plus, ImVec2& minus, float& box)
{
	ImVec2 origin;
	float side;
	mapRect(origin, side);

	box = pUI->ScaleY(84.0f);
	float gap = pUI->ScaleY(16.0f);

	plus = ImVec2(origin.x + side - box - gap, origin.y + side - box * 2.0f - gap * 2.0f);
	minus = ImVec2(plus.x, plus.y + box + gap);
}

void PauseMenu::mapBackButton(ImVec2& pos, ImVec2& box)
{
	ImVec2 screen = size();

	box = ImVec2(pUI->ScaleX(240.0f), pUI->ScaleY(80.0f));
	pos = ImVec2(screen.x - box.x - pUI->ScaleX(48.0f), pUI->ScaleY(28.0f));
}

void PauseMenu::clampMapCenter()
{
	float half = 0.5f / m_mapZoom;

	/* at zoom 1 the whole island is visible, so there is nothing to pan */
	if (half >= 0.5f)
	{
		m_mapCenter = ImVec2(0.5f, 0.5f);
		return;
	}

	if (m_mapCenter.x < half) m_mapCenter.x = half;
	if (m_mapCenter.x > 1.0f - half) m_mapCenter.x = 1.0f - half;
	if (m_mapCenter.y < half) m_mapCenter.y = half;
	if (m_mapCenter.y > 1.0f - half) m_mapCenter.y = 1.0f - half;
}

void PauseMenu::panMap(float dx, float dy)
{
	m_mapCenter.x -= dx;
	m_mapCenter.y -= dy;
	clampMapCenter();
}

/* scales the view while keeping the world point under anchor in place, which
   is what makes a pinch feel attached to the fingers */
void PauseMenu::zoomAt(float zoom, const ImVec2& anchor)
{
	if (zoom < MAP_ZOOM_MIN) zoom = MAP_ZOOM_MIN;
	if (zoom > MAP_ZOOM_MAX) zoom = MAP_ZOOM_MAX;
	if (zoom == m_mapZoom) return;

	ImVec2 origin;
	float side;
	mapRect(origin, side);

	ImVec2 mid(origin.x + side * 0.5f, origin.y + side * 0.5f);
	float old = side * m_mapZoom;

	float u = m_mapCenter.x + (anchor.x - mid.x) / old;
	float v = m_mapCenter.y + (anchor.y - mid.y) / old;

	m_mapZoom = zoom;

	float now = side * m_mapZoom;
	m_mapCenter.x = u - (anchor.x - mid.x) / now;
	m_mapCenter.y = v - (anchor.y - mid.y) / now;
	clampMapCenter();
}

void PauseMenu::setMapZoom(float zoom)
{
	ImVec2 origin;
	float side;
	mapRect(origin, side);

	/* buttons zoom around the middle of the window */
	zoomAt(zoom, ImVec2(origin.x + side * 0.5f, origin.y + side * 0.5f));
}

void PauseMenu::mapTouch(int id, TouchType type, const ImVec2& pos)
{
	if (m_page != PAGE_MAP) return;

	/* the touch hook numbers fingers 0..2; two are enough for a pinch */
	if (id < 0 || id > 1) return;

	int slot = id;

	ImVec2 origin;
	float side;
	mapRect(origin, side);

	ImVec2 plus, minus;
	float box;
	mapZoomButtons(plus, minus, box);

	ImVec2 back, backBox;
	mapBackButton(back, backBox);

	bool inMap = PointInRect(pos, origin, ImVec2(side, side));
	bool onPlus = PointInRect(pos, plus, ImVec2(box, box));
	bool onMinus = PointInRect(pos, minus, ImVec2(box, box));
	bool onBack = PointInRect(pos, back, backBox);

	if (type == TouchType::push)
	{
		m_mapDown[slot] = true;
		m_mapFinger[slot] = pos;
		m_mapButton[slot] = MAP_BTN_NONE;

		/* buttons win over gestures, so a thumb resting on the map never
		   swallows a tap on + or - */
		if (onPlus) m_mapButton[slot] = MAP_BTN_IN;
		else if (onMinus) m_mapButton[slot] = MAP_BTN_OUT;
		else if (onBack) m_mapButton[slot] = MAP_BTN_BACK;

		if (m_mapButton[slot] != MAP_BTN_NONE)
		{
			if (m_mapDragSlot == slot) m_mapDragSlot = -1;
			return;
		}

		/* second finger on the map while the first one drags: pinch from now
		   on, which also means this touch can never close the page */
		if (slot == 1 && m_mapDown[0] && m_mapDragSlot == 0)
		{
			m_mapPinch = FingerDistance(m_mapFinger[0], m_mapFinger[1]);
			m_mapDragSlot = -1;
			m_mapMoved = true;
			return;
		}

		if (slot == 0 && m_mapDragSlot < 0)
		{
			m_mapMoved = false;
			m_mapLast = pos;
			m_mapDragSlot = inMap ? slot : -1;
		}

		return;
	}

	if (type == TouchType::move)
	{
		if (!m_mapDown[slot]) return;

		m_mapFinger[slot] = pos;

		if (m_mapPinch > 0.0f && m_mapDown[0] && m_mapDown[1])
		{
			float dist = FingerDistance(m_mapFinger[0], m_mapFinger[1]);

			if (dist > 1.0f)
			{
				ImVec2 mid((m_mapFinger[0].x + m_mapFinger[1].x) * 0.5f,
					(m_mapFinger[0].y + m_mapFinger[1].y) * 0.5f);

				zoomAt(m_mapZoom * (dist / m_mapPinch), mid);
				m_mapPinch = dist;
			}

			m_mapMoved = true;
			return;
		}

		if (m_mapDragSlot != slot) return;

		float dx = pos.x - m_mapLast.x;
		float dy = pos.y - m_mapLast.y;
		m_mapLast = pos;

		/* the touch hook reports one pointer at a time, so a finger landing
		   elsewhere arrives as one long jump; drop it instead of throwing
		   the view across the island */
		if (dx > side * 0.5f || dx < -side * 0.5f ||
			dy > side * 0.5f || dy < -side * 0.5f)
			return;

		if (dx != 0.0f || dy != 0.0f) m_mapMoved = true;

		panMap(dx / (side * m_mapZoom), dy / (side * m_mapZoom));
		return;
	}

	if (type != TouchType::pop) return;

	if (!m_mapDown[slot]) return;

	m_mapDown[slot] = false;
	m_mapFinger[slot] = pos;

	/* a button release is handled first, even when another finger is still
	   resting on the map */
	if (m_mapButton[slot] != MAP_BTN_NONE)
	{
		switch (m_mapButton[slot])
		{
		case MAP_BTN_IN:
			if (onPlus) setMapZoom(m_mapZoom * MAP_ZOOM_STEP);
			break;
		case MAP_BTN_OUT:
			if (onMinus) setMapZoom(m_mapZoom / MAP_ZOOM_STEP);
			break;
		case MAP_BTN_BACK:
			if (onBack) m_page = PAGE_HOME;
			break;
		}

		m_mapButton[slot] = MAP_BTN_NONE;
		if (!m_mapDown[0] && !m_mapDown[1]) m_mapMoved = false;
		return;
	}

	if (m_mapPinch > 0.0f)
	{
		m_mapPinch = 0.0f;

		/* one finger of the pinch lifted: the other one goes back to panning */
		int other = m_mapDown[0] ? 0 : (m_mapDown[1] ? 1 : -1);
		if (other >= 0)
		{
			m_mapLast = m_mapFinger[other];
			m_mapDragSlot = other;
			return;
		}
	}
	else if (m_mapDown[0] || m_mapDown[1])
	{
		if (m_mapDragSlot == slot) m_mapDragSlot = -1;
		return;
	}

	/* last finger up: a tap on the dark border leaves the map page */
	if (!m_mapMoved && !inMap) m_page = PAGE_HOME;

	m_mapDragSlot = -1;
	m_mapMoved = false;
	m_mapPinch = 0.0f;
}

void PauseMenu::touchEvent(const ImVec2& pos, TouchType type)
{
	if (!visible()) return;

	/* the map page is fed by mapTouch(), which also knows the finger id;
	   handling the plain point here too would count every drag twice */
	if (m_page == PAGE_MAP) return;

	if (type == TouchType::push)
	{
		m_iPressedRow = hitTest(pos, pageRowCount());
		return;
	}

	if (type != TouchType::pop) return;

	int pressed = m_iPressedRow;
	m_iPressedRow = -1;

	if (pressed >= 0 && hitTest(pos, pageRowCount()) == pressed)
	{
		activate(pressed, pos);
		return;
	}

	/* tapping the game world closes the menu, tapping the panel does nothing */
	ImVec2 p = panelPos();
	ImVec2 s = panelSize();
	if (!PointInRect(pos, p, s)) close();
}

void PauseMenu::drawHeader(ImGuiRenderer* renderer, const char* title)
{
	ImVec2 p = panelPos();
	ImVec2 s = panelSize();
	float radius = pUI->ScaleY(28.0f);

	/* slight dim so the panel text stays readable over a bright scene */
	renderer->drawRect(ImVec2(0.0f, 0.0f), size(), ImColor(0, 0, 0, 60), true);

	/* glass body, then a darker band on the left edge for depth */
	renderer->drawRect(p, p + s, ImColor(6, 12, 30, 180), true, 1.0f, radius);
	renderer->drawRectFilledMulticolor(p, p + ImVec2(s.x * 0.55f, s.y),
		ImColor(4, 8, 22, 70), ImColor(4, 8, 22, 0),
		ImColor(4, 8, 22, 0), ImColor(4, 8, 22, 70));
	renderer->drawRect(p, p + s, ImColor(120, 165, 255, 60), false, 1.0f, radius);

	/* accent bar */
	renderer->drawRect(p + ImVec2(0.0f, pUI->ScaleY(150.0f)),
		p + ImVec2(pUI->ScaleX(4.0f), s.y - pUI->ScaleY(150.0f)),
		ImColor(110, 160, 255, 210), true);

	/* header */
	renderer->drawText(p + ImVec2(pUI->ScaleX(40.0f), pUI->ScaleY(52.0f)),
		ImColor(150, 180, 230, 220), "SEARCH ROLEPLAY", false, pUI->ScaleY(26.0f));
	renderer->drawText(p + ImVec2(pUI->ScaleX(40.0f), pUI->ScaleY(96.0f)),
		ImColor(255, 255, 255, 255), title, false, pUI->ScaleY(64.0f));
}

void PauseMenu::drawRow(ImGuiRenderer* renderer, int index, const char* caption, const char* value)
{
	ImVec2 rp = rowPos(index);
	ImVec2 rs = rowSize();
	float font = pUI->ScaleY(38.0f);

	renderer->drawRect(rp, rp + rs,
		m_iPressedRow == index ? ImColor(255, 255, 255, 48) : ImColor(255, 255, 255, 16),
		true, 1.0f, pUI->ScaleY(18.0f));

	float textY = (rs.y - font) * 0.5f;
	renderer->drawText(rp + ImVec2(pUI->ScaleX(28.0f), textY),
		ImColor(245, 248, 255, 255), caption, false, font);

	/* right side: a value for toggles, an arrow for the rows that open a page */
	const char* right = value ? value : ">";
	ImVec2 rightSize = renderer->calculateTextSize(right, font);
	renderer->drawText(rp + ImVec2(rs.x - rightSize.x - pUI->ScaleX(28.0f), textY),
		value ? ImColor(110, 200, 150, 240) : ImColor(150, 175, 220, 200), right, false, font);
}

void PauseMenu::drawSliderRow(ImGuiRenderer* renderer, int index, const char* caption, int percent)
{
	ImVec2 rp = rowPos(index);
	ImVec2 rs = rowSize();
	float font = pUI->ScaleY(34.0f);

	renderer->drawRect(rp, rp + rs,
		m_iPressedRow == index ? ImColor(255, 255, 255, 48) : ImColor(255, 255, 255, 16),
		true, 1.0f, pUI->ScaleY(18.0f));

	renderer->drawText(rp + ImVec2(pUI->ScaleX(28.0f), pUI->ScaleY(12.0f)),
		ImColor(245, 248, 255, 255), caption, false, font);

	char value[8];
	snprintf(value, sizeof(value), "%d%%", percent);
	ImVec2 valueSize = renderer->calculateTextSize(value, font);
	renderer->drawText(rp + ImVec2(rs.x - valueSize.x - pUI->ScaleX(28.0f), pUI->ScaleY(12.0f)),
		ImColor(110, 200, 150, 240), value, false, font);

	float trackX = rp.x + pUI->ScaleX(28.0f);
	float trackW = rs.x - pUI->ScaleX(56.0f);
	float trackY = rp.y + rs.y - pUI->ScaleY(24.0f);
	float trackH = pUI->ScaleY(10.0f);

	renderer->drawRect(ImVec2(trackX, trackY), ImVec2(trackX + trackW, trackY + trackH),
		ImColor(255, 255, 255, 34), true, 1.0f, trackH * 0.5f);
	renderer->drawRect(ImVec2(trackX, trackY),
		ImVec2(trackX + trackW * (percent / 100.0f), trackY + trackH),
		ImColor(110, 160, 255, 220), true, 1.0f, trackH * 0.5f);
}

void PauseMenu::drawFooter(ImGuiRenderer* renderer)
{
	ImVec2 p = panelPos();
	ImVec2 s = panelSize();

	std::string version = std::string("version ") + SRP_MOBILE_VERSION;
	float footerFont = pUI->ScaleY(26.0f);
	ImVec2 versionSize = renderer->calculateTextSize(version, footerFont);
	renderer->drawText(p + ImVec2(s.x - versionSize.x - pUI->ScaleX(36.0f),
		s.y - pUI->ScaleY(48.0f)),
		ImColor(140, 165, 205, 190), version, false, footerFont);
}

void PauseMenu::drawHome(ImGuiRenderer* renderer)
{
	drawHeader(renderer, "GAME MENU");

	ImVec2 p = panelPos();

	/* connection state */
	bool online = pNetGame && pNetGame->GetRakClient() && pNetGame->GetRakClient()->IsConnected();
	float dot = pUI->ScaleY(22.0f);
	ImVec2 dotPos = p + ImVec2(pUI->ScaleX(44.0f), pUI->ScaleY(214.0f));
	renderer->drawRect(dotPos, dotPos + ImVec2(dot, dot),
		online ? ImColor(60, 220, 120) : ImColor(220, 90, 90), true, 1.0f, dot * 0.5f);
	renderer->drawText(dotPos + ImVec2(dot + pUI->ScaleX(14.0f), -pUI->ScaleY(8.0f)),
		ImColor(170, 195, 235, 230), online ? "Online" : "Offline", false, pUI->ScaleY(30.0f));

	drawRow(renderer, HOME_RESUME, "Resume", nullptr);
	drawRow(renderer, HOME_MAP, "Map", nullptr);
	drawRow(renderer, HOME_SETTINGS, "Settings", nullptr);
	drawRow(renderer, HOME_QUIT, "Quit game", nullptr);

	drawFooter(renderer);
}

void PauseMenu::drawSettings(ImGuiRenderer* renderer)
{
	drawHeader(renderer, "SETTINGS");

	drawRow(renderer, SET_FPS, "FPS counter", pSettings->Get().iFPSCounter ? "ON" : "OFF");
	drawRow(renderer, SET_KEYBOARD, "Android keyboard", pSettings->Get().iAndroidKeyboard ? "ON" : "OFF");
	drawRow(renderer, SET_VOICE, "Voice chat", pSettings->Get().bVoiceChatEnable ? "ON" : "OFF");
	drawSliderRow(renderer, SET_MUSIC, "Music volume", pSettings->Get().iMusicVolume);
	drawSliderRow(renderer, SET_EFFECTS, "Sound effects", pSettings->Get().iEffectsVolume);
	drawRow(renderer, SET_BACK, "Back", nullptr);

	drawFooter(renderer);
}

void PauseMenu::drawMap(ImGuiRenderer* renderer)
{
	ImVec2 screen = size();

	renderer->drawRect(ImVec2(0.0f, 0.0f), screen, ImColor(4, 8, 18, 240), true);

	ImVec2 origin;
	float side;
	mapRect(origin, side);

	ImVec2 end = origin + ImVec2(side, side);

	if (s_bMapReady)
	{
		/* the window shows 1/zoom of the island: at zoom 1 the whole square,
		   which is what the front end map shows before the player pinches */
		float span = side * m_mapZoom;
		float tile = span / (float)MAP_TILES;
		ImVec2 topLeft(origin.x + side * 0.5f - m_mapCenter.x * span,
			origin.y + side * 0.5f - m_mapCenter.y * span);

		renderer->pushClipRect(origin, end);

		for (int y = 0; y < MAP_TILES; y++)
		{
			/* the engine draws its own map screen the same way: texture index
			   x + y*12, row 0 on top, so laying rows out downward matches it */
			for (int x = 0; x < MAP_TILES; x++)
			{
				RwTexture* tex = s_mapTiles[y * MAP_TILES + x];
				if (!tex || !tex->raster) continue;

				ImVec2 a(topLeft.x + tile * x, topLeft.y + tile * y);
				if (a.x + tile < origin.x || a.y + tile < origin.y) continue;
				if (a.x > end.x || a.y > end.y) continue;

				renderer->drawImage(a, a + ImVec2(tile, tile), (ImTextureID)tex->raster);
			}
		}

		renderer->popClipRect();

		ImVec2 me;
		if (PlayerMapPoint(me))
		{
			float dot = pUI->ScaleY(26.0f);
			ImVec2 dotPos(topLeft.x + span * me.x - dot * 0.5f,
				topLeft.y + span * me.y - dot * 0.5f);

			/* the marker sits outside the clip, so keep it off once the view
			   has been panned away from the player */
			if (dotPos.x + dot > origin.x && dotPos.x < end.x &&
				dotPos.y + dot > origin.y && dotPos.y < end.y)
			{
				renderer->drawRect(dotPos, dotPos + ImVec2(dot, dot),
					ImColor(255, 70, 70, 255), true, 1.0f, dot * 0.5f);
				renderer->drawRect(dotPos, dotPos + ImVec2(dot, dot),
					ImColor(255, 255, 255, 210), false, pUI->ScaleY(3.0f), dot * 0.5f);
			}
		}

		renderer->drawRect(origin, end, ImColor(120, 165, 255, 80), false, pUI->ScaleY(2.0f));

		/* zoom buttons, bottom right of the map square */
		ImVec2 plus, minus;
		float box;
		mapZoomButtons(plus, minus, box);

		ImVec2 buttons[2] = { plus, minus };
		const char* glyphs[2] = { "+", "-" };

		for (int i = 0; i < 2; i++)
		{
			renderer->drawRect(buttons[i], buttons[i] + ImVec2(box, box),
				ImColor(10, 20, 40, 210), true, 1.0f, pUI->ScaleY(14.0f));
			renderer->drawRect(buttons[i], buttons[i] + ImVec2(box, box),
				ImColor(120, 165, 255, 130), false, pUI->ScaleY(2.0f), pUI->ScaleY(14.0f));

			float font = pUI->ScaleY(54.0f);
			ImVec2 glyphSize = renderer->calculateTextSize(glyphs[i], font);
			renderer->drawText(buttons[i] + ImVec2((box - glyphSize.x) * 0.5f,
				(box - font) * 0.5f), ImColor(235, 242, 255, 240), glyphs[i], false, font);
		}
	}
	else
	{
		const char* msg = "Peta tidak tersedia di data game ini";
		float font = pUI->ScaleY(34.0f);
		ImVec2 msgSize = renderer->calculateTextSize(msg, font);
		renderer->drawText(ImVec2((screen.x - msgSize.x) * 0.5f, (screen.y - font) * 0.5f),
			ImColor(200, 210, 230, 230), msg, false, font);
	}

	renderer->drawText(ImVec2(pUI->ScaleX(48.0f), pUI->ScaleY(40.0f)),
		ImColor(255, 255, 255, 255), "PETA SAN ANDREAS", false, pUI->ScaleY(46.0f));

	/* back button, top right, like the engine's own map screen */
	ImVec2 back, backBox;
	mapBackButton(back, backBox);

	renderer->drawRect(back, back + backBox, ImColor(10, 20, 40, 210),
		true, 1.0f, pUI->ScaleY(18.0f));
	renderer->drawRect(back, back + backBox, ImColor(120, 165, 255, 130),
		false, pUI->ScaleY(2.0f), pUI->ScaleY(18.0f));

	{
		const char* label = "< Kembali";
		float font = pUI->ScaleY(34.0f);
		ImVec2 labelSize = renderer->calculateTextSize(label, font);
		renderer->drawText(back + ImVec2((backBox.x - labelSize.x) * 0.5f,
			(backBox.y - font) * 0.5f), ImColor(235, 242, 255, 240), label, false, font);
	}

	const char* hint = "Cubit atau tombol +/- untuk zoom, geser untuk pindah";
	float hintFont = pUI->ScaleY(28.0f);
	ImVec2 hintSize = renderer->calculateTextSize(hint, hintFont);
	renderer->drawText(ImVec2((screen.x - hintSize.x) * 0.5f, origin.y + side + pUI->ScaleY(22.0f)),
		ImColor(160, 185, 225, 220), hint, false, hintFont);
}

void PauseMenu::draw(ImGuiRenderer* renderer)
{
	if (!visible()) return;

	switch (m_page)
	{
	case PAGE_MAP:
		drawMap(renderer);
		break;
	case PAGE_SETTINGS:
		drawSettings(renderer);
		break;
	default:
		drawHome(renderer);
		break;
	}
}