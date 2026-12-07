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
#define SRP_MOBILE_VERSION "1.0.22"

#define ROW_COUNT 4
#define SETTINGS_ROW_COUNT 4
#define MAP_TILES 12
#define MAP_TILE_TOTAL (MAP_TILES * MAP_TILES)

enum eHomeRow { HOME_RESUME, HOME_MAP, HOME_SETTINGS, HOME_QUIT };
enum eSettingsRow { SET_FPS, SET_KEYBOARD, SET_VOICE, SET_BACK };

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
	fclose(fp);
}

PauseMenu::PauseMenu()
{
	m_page = PAGE_HOME;
	m_iPressedRow = -1;
}

ImVec2 PauseMenu::panelPos()
{
	return absolutePosition() + ImVec2(pUI->ScaleX(64.0f), pUI->ScaleY(72.0f));
}

ImVec2 PauseMenu::panelSize()
{
	return ImVec2(pUI->ScaleX(600.0f), size().y - pUI->ScaleY(144.0f));
}

ImVec2 PauseMenu::rowSize()
{
	return ImVec2(panelSize().x - pUI->ScaleX(72.0f), pUI->ScaleY(104.0f));
}

ImVec2 PauseMenu::rowPos(int index)
{
	return panelPos() + ImVec2(pUI->ScaleX(36.0f),
		pUI->ScaleY(330.0f) + (pUI->ScaleY(104.0f) + pUI->ScaleY(16.0f)) * index);
}

int PauseMenu::pageRowCount()
{
	return m_page == PAGE_SETTINGS ? SETTINGS_ROW_COUNT : ROW_COUNT;
}

int PauseMenu::hitTest(const ImVec2& pos, int rows)
{
	for (int i = 0; i < rows; i++)
	{
		ImVec2 p = rowPos(i);
		ImVec2 s = rowSize();
		if (pos.x >= p.x && pos.x < p.x + s.x && pos.y >= p.y && pos.y < p.y + s.y)
			return i;
	}
	return -1;
}

void PauseMenu::open()
{
	m_page = PAGE_HOME;
	m_iPressedRow = -1;
	setVisible(true);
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

	if (page == PAGE_MAP && !s_bMapTried)
		LoadMapTiles();
}

void PauseMenu::activate(int index)
{
	if (m_page == PAGE_SETTINGS)
	{
		switch (index)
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
		default:
			m_page = PAGE_HOME;
			return;
		}

		SaveSettingsOverride();
		return;
	}

	switch (index)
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

void PauseMenu::touchEvent(const ImVec2& pos, TouchType type)
{
	if (!visible()) return;

	/* the map owns the whole screen: any tap goes back to the menu */
	if (m_page == PAGE_MAP)
	{
		if (type == TouchType::pop) m_page = PAGE_HOME;
		return;
	}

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
		activate(pressed);
		return;
	}

	/* tapping the game world closes the menu, tapping the panel does nothing */
	ImVec2 p = panelPos();
	ImVec2 s = panelSize();
	bool inside = pos.x >= p.x && pos.x < p.x + s.x && pos.y >= p.y && pos.y < p.y + s.y;
	if (!inside) close();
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
	drawRow(renderer, SET_BACK, "Back", nullptr);

	drawFooter(renderer);
}

void PauseMenu::drawMap(ImGuiRenderer* renderer)
{
	ImVec2 screen = size();

	renderer->drawRect(ImVec2(0.0f, 0.0f), screen, ImColor(4, 8, 18, 240), true);

	float side = screen.x < screen.y ? screen.x : screen.y;
	side *= 0.84f;
	ImVec2 origin((screen.x - side) * 0.5f, (screen.y - side) * 0.5f);

	if (s_bMapReady)
	{
		float tile = side / (float)MAP_TILES;
		renderer->pushClipRect(origin, origin + ImVec2(side, side));

		for (int y = 0; y < MAP_TILES; y++)
		{
			/* the engine draws its own map screen the same way: texture index
			   x + y*12, row 0 on top, so laying rows out downward matches it */
			for (int x = 0; x < MAP_TILES; x++)
			{
				RwTexture* tex = s_mapTiles[y * MAP_TILES + x];
				if (!tex || !tex->raster) continue;

				ImVec2 a(origin.x + tile * x, origin.y + tile * y);
				renderer->drawImage(a, a + ImVec2(tile, tile), (ImTextureID)tex->raster);
			}
		}

		renderer->popClipRect();

		ImVec2 me;
		if (PlayerMapPoint(me))
		{
			float dot = pUI->ScaleY(26.0f);
			ImVec2 dotPos(origin.x + side * me.x - dot * 0.5f,
				origin.y + side * me.y - dot * 0.5f);

			renderer->drawRect(dotPos, dotPos + ImVec2(dot, dot),
				ImColor(255, 70, 70, 255), true, 1.0f, dot * 0.5f);
			renderer->drawRect(dotPos, dotPos + ImVec2(dot, dot),
				ImColor(255, 255, 255, 210), false, pUI->ScaleY(2.0f), dot * 0.5f);
		}

		renderer->drawRect(origin, origin + ImVec2(side, side),
			ImColor(120, 165, 255, 80), false, pUI->ScaleY(2.0f));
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

	const char* hint = "Ketuk untuk kembali";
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