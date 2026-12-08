#include <math.h>

#include "../gui.h"
#include "../../main.h"
#include "../../settings.h"
#include "../../vendor/armhook/patch.h"
#include "../../game/game.h"
#include "../../game/Timer.h"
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
#define SRP_MOBILE_VERSION "1.0.25"

#define ROW_COUNT 4
#define SETTINGS_ROW_COUNT 6

enum eHomeRow { HOME_RESUME, HOME_MAP, HOME_SETTINGS, HOME_QUIT };
enum eSettingsRow { SET_FPS, SET_KEYBOARD, SET_VOICE, SET_MUSIC, SET_EFFECTS, SET_BACK };
enum eMapButton { MAP_BTN_NONE, MAP_BTN_IN, MAP_BTN_OUT, MAP_BTN_BACK };

/* The map page is the game's own pause map, not a lookalike. These are the
   exact three functions the front end runs for its map screen:
     Menu_MapInitPause  centres on the player and clamps to the island
     Menu_MapUpdate(dt) wraps the whole gesture layer (drag, pinch, double tap,
                        the +/- buttons) and polls the pointers itself
     Menu_MapRender     draws the 144 radar sections plus labels and buttons
   Nothing is reimplemented here, so pan and zoom behave like the original. */
static void MapInitPause()
{
	CHook::CallFunction<void>(g_libGTASA + (VER_x32 ? 0x2A99BC + 1 : 0x368994));
}

static void MapUpdate(float dt)
{
	CHook::CallFunction<void>(g_libGTASA + (VER_x32 ? 0x2A9AB8 + 1 : 0x368A58), dt);
}

static void MapRender()
{
	CHook::CallFunction<void>(g_libGTASA + (VER_x32 ? 0x2AAD00 + 1 : 0x3699C0));
}

/* The map view lives in the single gMobileMenu object: zoom at +0x78 is half
   the visible span in map units, the centre at +0x7c/+0x80 (armv7 +0x58/+0x5c/
   +0x60, that build is 0x20 bytes smaller). The engine's own +/- buttons and
   drag write those same floats, so writing them here is the original behaviour
   rather than a copy of it. */
static float* MapZoom()
{
	return (float*)(g_libGTASA + (VER_x32 ? 0x6E0074 : 0x8BE780) + (VER_x32 ? 0x58 : 0x78));
}

static float* MapCentreX() { return MapZoom() + 1; }
static float* MapCentreY() { return MapZoom() + 2; }

/* gMobileMenu+0x8d is the engine's "map screen is up" flag (armv7 +0x6d).
   Menu_MapUpdate ends in TextureDatabaseRuntime::UpdateStreaming(dt*2,
   flush = flag == 0), and a flush loads the whole queue in one frame. The
   engine only ever calls it with the flag up, so this page has to raise it
   around its own calls or the first Menu_MapUpdate(0) inside
   Menu_MapInitPause stalls the client. */
static unsigned char* MapOpenFlag()
{
	return (unsigned char*)(g_libGTASA + (VER_x32 ? 0x6E0074 : 0x8BE780) + (VER_x32 ? 0x6D : 0x8D));
}

/* Menu_MapRender draws centre +- zoom, so zoom is the visible half span and
   224 (half the island height, 448) is already the whole map; the engine's own
   300..1100 has no valid centre and opens miles away. Kept under 224. */
#define MAP_WIDTH 640.0f
#define MAP_HEIGHT 448.0f
#define MAP_ZOOM_MIN 110.0f
#define MAP_ZOOM_MAX 224.0f
#define MAP_ZOOM_INIT 150.0f
#define MAP_ZOOM_STEP 1.35f

/* NaN fails every comparison below, so it lands on the fallbacks too. */
static void SanitizeMapState()
{
	float z = *MapZoom();

	if (!(z >= MAP_ZOOM_MIN && z <= MAP_ZOOM_MAX)) z = MAP_ZOOM_INIT;
	*MapZoom() = z;

	float x = *MapCentreX();
	float y = *MapCentreY();

	if (!(x >= z && x <= MAP_WIDTH - z)) x = MAP_WIDTH * 0.5f;
	if (!(y >= z && y <= MAP_HEIGHT - z)) y = MAP_HEIGHT * 0.5f;

	*MapCentreX() = x;
	*MapCentreY() = y;
}

/* Menu_MapRender stretches m_pWidgets[WIDGET_MAP] to the whole screen and
   nothing ever shrinks it back, which would leave an invisible blocker over
   the HUD for the rest of the session. Both engine calls get a null slot
   instead: the draw falls back to the screen size it already read, and the
   update skips its own pointer gestures, which we drive ourselves. */
static void** MapWidgetSlot()
{
	void** widgets = *(void***)(g_libGTASA + (VER_x32 ? 0x679474 : 0x850910));
	return widgets ? &widgets[0x96] : nullptr;
}

static float FingerDistance(const ImVec2& a, const ImVec2& b)
{
	float dx = a.x - b.x;
	float dy = a.y - b.y;
	return sqrtf(dx * dx + dy * dy);
}

static bool PointInRect(const ImVec2& p, const ImVec2& a, const ImVec2& size)
{
	return p.x >= a.x && p.x < a.x + size.x && p.y >= a.y && p.y < a.y + size.y;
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

	m_mapLast = ImVec2(0.0f, 0.0f);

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

	/* the radar tiles live in their own texture database and nothing else in
	   the client loads it; Menu_MapRender draws from it */
	if (!TextureDatabaseRuntime::GetDatabase("radar"))
		TextureDatabaseRuntime::Register(
			TextureDatabaseRuntime::Load("radar", false, TextureDatabaseFormat::DF_Default));

	/* the map has to know the zoom before it recentres, it reads it to decide
	   how far the centre may move */
	*MapZoom() = MAP_ZOOM_INIT;

	/* Menu_MapInitPause calls Menu_MapUpdate(0) itself; without the map flag
	   that first update flushes the streaming queue in one go */
	unsigned char mapOpen = *MapOpenFlag();
	*MapOpenFlag() = 1;
	MapInitPause();
	SanitizeMapState();
	*MapOpenFlag() = mapOpen;

	m_mapDown[0] = false;
	m_mapDown[1] = false;
	m_mapButton[0] = MAP_BTN_NONE;
	m_mapButton[1] = MAP_BTN_NONE;
	m_mapDragSlot = -1;
	m_mapPinch = 0.0f;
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

void PauseMenu::mapZoomButtons(ImVec2& plus, ImVec2& minus, float& box)
{
	/* the engine's own map fills the screen, so the buttons sit in the corner */
	ImVec2 screen = size();

	box = pUI->ScaleY(84.0f);
	float gap = pUI->ScaleY(16.0f);

	plus = ImVec2(screen.x - box - gap, screen.y - box * 2.0f - gap * 2.0f);
	minus = ImVec2(plus.x, plus.y + box + gap);
}

void PauseMenu::mapBackButton(ImVec2& pos, ImVec2& box)
{
	/* top left, like the front end's own map screen */
	box = ImVec2(pUI->ScaleX(240.0f), pUI->ScaleY(80.0f));
	pos = ImVec2(pUI->ScaleX(48.0f), pUI->ScaleY(28.0f));
}

/* Menu_MapUpdate pulls the centre back so that centre +- zoom stays on the
   640x448 canvas; the zoom cap keeps that window non-empty. Same box is
   re-applied here so a drag can never leave the island between frames. */
void PauseMenu::clampMapCentre()
{
	SanitizeMapState();
}

/* drag one pixel -> 448/H map units, the same factor Menu_MapUpdate uses, so
   the map follows the finger on both axes; the clamp then stops it at the edge */
void PauseMenu::mapPan(const ImVec2& delta)
{
	float perPixel = MAP_HEIGHT / (float)RsGlobal->maximumHeight;

	*MapCentreX() += delta.x * perPixel;
	*MapCentreY() += delta.y * perPixel;
	clampMapCentre();
}

/* Zoom is the engine's own scale and it is the half span the renderer draws
   around the centre, so a bigger number is farther away: zooming in divides. */
void PauseMenu::mapScaleZoom(float factor)
{
	if (!(factor > 0.0f)) return;

	float next = *MapZoom() * factor;

	if (!(next > 0.0f)) return;

	if (next < MAP_ZOOM_MIN) next = MAP_ZOOM_MIN;
	if (next > MAP_ZOOM_MAX) next = MAP_ZOOM_MAX;

	*MapZoom() = next;
	clampMapCentre();
}

void PauseMenu::mapTouch(int id, TouchType type, const ImVec2& pos)
{
	if (m_page != PAGE_MAP) return;

	/* the touch hook numbers fingers 0..2; two are enough for a pinch */
	if (id < 0 || id > 1) return;

	int slot = id;

	ImVec2 plus, minus;
	float box;
	mapZoomButtons(plus, minus, box);

	ImVec2 back, backBox;
	mapBackButton(back, backBox);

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

		/* second finger while the first one drags: pinch from now on */
		if (slot == 1 && m_mapDown[0] && m_mapDragSlot == 0)
		{
			m_mapPinch = FingerDistance(m_mapFinger[0], m_mapFinger[1]);
			m_mapDragSlot = -1;
			return;
		}

		if (slot == 0 && m_mapDragSlot < 0)
		{
			m_mapLast = pos;
			m_mapDragSlot = slot;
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
				/* fingers apart means closer in, and the zoom is the visible
				   half span, so the ratio is applied inverted */
				mapScaleZoom(m_mapPinch / dist);
				m_mapPinch = dist;
			}

			return;
		}

		if (m_mapDragSlot != slot) return;

		ImVec2 delta(pos.x - m_mapLast.x, pos.y - m_mapLast.y);
		m_mapLast = pos;

		/* the hook reports one pointer at a time, so a finger landing
		   elsewhere arrives as one long jump; drop it instead of throwing the
		   view across the island */
		if (delta.x > size().x * 0.5f || delta.x < -size().x * 0.5f ||
			delta.y > size().y * 0.5f || delta.y < -size().y * 0.5f)
			return;

		mapPan(delta);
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
			/* zoom is the visible half span, so zooming in shrinks it */
			if (onPlus) mapScaleZoom(1.0f / MAP_ZOOM_STEP);
			break;
		case MAP_BTN_OUT:
			if (onMinus) mapScaleZoom(MAP_ZOOM_STEP);
			break;
		case MAP_BTN_BACK:
			if (onBack) m_page = PAGE_HOME;
			break;
		}

		m_mapButton[slot] = MAP_BTN_NONE;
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

	/* last finger up: only the back button leaves the map, everything else is
	   the map's own surface */
	m_mapDragSlot = -1;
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
	/* This page is the engine's own map screen. Menu_MapUpdate streams the 144
	   radar sections around the centre and Menu_MapRender draws them straight
	   to the screen, so both have to run here - and the draw has to happen
	   before anything ImGui queues for this frame. */
	void** slot = MapWidgetSlot();
	void* widget = slot ? *slot : nullptr;
	if (slot) *slot = nullptr;

	/* see MapOpenFlag(): without the flag Menu_MapUpdate flushes the whole
	   streaming queue in one go, inside this render pass */
	unsigned char mapOpen = *MapOpenFlag();
	*MapOpenFlag() = 1;

	/* Menu_MapUpdate feeds this dt straight to UpdateStreaming(dt*2), so a
	   stalled frame must not hand it a huge budget (NaN lands on the min) */
	float dt = CTimer::GetTimeStepInSeconds();
	if (!(dt > 0.001f)) dt = 0.001f;
	if (dt > 0.1f) dt = 0.1f;

	SanitizeMapState();
	MapUpdate(dt);
	SanitizeMapState();
	MapRender();

	*MapOpenFlag() = mapOpen;

	if (slot) *slot = widget;

	ImVec2 screen = size();

	/* zoom, bottom right, drawn and driven by this page */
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

	/* back button, top left, like the engine's own map screen */
	ImVec2 back, backBox;
	mapBackButton(back, backBox);

	renderer->drawRect(back, back + backBox, ImColor(10, 20, 40, 210),
		true, 1.0f, pUI->ScaleY(18.0f));
	renderer->drawRect(back, back + backBox, ImColor(120, 165, 255, 130),
		false, pUI->ScaleY(2.0f), pUI->ScaleY(18.0f));

	{
		const char* label = "Close";
		float font = pUI->ScaleY(34.0f);
		ImVec2 labelSize = renderer->calculateTextSize(label, font);
		renderer->drawText(back + ImVec2((backBox.x - labelSize.x) * 0.5f,
			(backBox.y - font) * 0.5f), ImColor(235, 242, 255, 240), label, false, font);
	}

	const char* hint = "Pinch or +/- to zoom, drag to move";
	float hintFont = pUI->ScaleY(28.0f);
	ImVec2 hintSize = renderer->calculateTextSize(hint, hintFont);
	renderer->drawText(ImVec2((screen.x - hintSize.x) * 0.5f, screen.y - pUI->ScaleY(56.0f)),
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