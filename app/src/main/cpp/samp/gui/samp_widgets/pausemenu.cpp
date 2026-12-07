#include "../gui.h"
#include "../../game/game.h"
#include "../../net/netgame.h"
#include "../../java/jniutil.h"

extern UI* pUI;
extern CGame* pGame;
extern CNetGame* pNetGame;
extern CJavaWrapper* pJavaWrapper;

/* shortcut: app version is duplicated from app/build.gradle, bump both together */
#define SRP_MOBILE_VERSION "1.0.21"

#define ROW_COUNT 2

PauseMenu::PauseMenu()
{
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

int PauseMenu::hitTest(const ImVec2& pos)
{
	for (int i = 0; i < ROW_COUNT; i++)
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
	m_iPressedRow = -1;
	setVisible(true);
}

void PauseMenu::close()
{
	m_iPressedRow = -1;
	setVisible(false);
}

void PauseMenu::toggle()
{
	if (visible()) close();
	else open();
}

void PauseMenu::activate(int index)
{
	if (index != 1)
	{
		close();
		return;
	}

	/* quit: same teardown order as MainMenuScreen::OnExit */
	close();
	if (pNetGame && pNetGame->GetRakClient())
		pNetGame->GetRakClient()->Disconnect(0);
	if (pGame) pGame->bIsGameExiting = true;
	if (pJavaWrapper) pJavaWrapper->exitGame();
}

void PauseMenu::touchEvent(const ImVec2& pos, TouchType type)
{
	if (!visible()) return;

	if (type == TouchType::push)
	{
		m_iPressedRow = hitTest(pos);
		return;
	}

	if (type != TouchType::pop) return;

	int pressed = m_iPressedRow;
	m_iPressedRow = -1;

	if (pressed >= 0 && hitTest(pos) == pressed)
	{
		activate(pressed);
		return;
	}

	/* tapping the game world closes the menu */
	ImVec2 p = panelPos();
	ImVec2 s = panelSize();
	bool inside = pos.x >= p.x && pos.x < p.x + s.x && pos.y >= p.y && pos.y < p.y + s.y;
	if (!inside) close();
}

void PauseMenu::draw(ImGuiRenderer* renderer)
{
	if (!visible()) return;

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
		ImColor(255, 255, 255, 255), "GAME MENU", false, pUI->ScaleY(64.0f));

	/* connection state */
	bool online = pNetGame && pNetGame->GetRakClient() && pNetGame->GetRakClient()->IsConnected();
	float dot = pUI->ScaleY(22.0f);
	ImVec2 dotPos = p + ImVec2(pUI->ScaleX(44.0f), pUI->ScaleY(214.0f));
	renderer->drawRect(dotPos, dotPos + ImVec2(dot, dot),
		online ? ImColor(60, 220, 120) : ImColor(220, 90, 90), true, 1.0f, dot * 0.5f);
	renderer->drawText(dotPos + ImVec2(dot + pUI->ScaleX(14.0f), -pUI->ScaleY(8.0f)),
		ImColor(170, 195, 235, 230), online ? "Online" : "Offline", false, pUI->ScaleY(30.0f));

	/* rows */
	static const char* captions[ROW_COUNT] = { "Resume", "Quit game" };
	float font = pUI->ScaleY(38.0f);

	for (int i = 0; i < ROW_COUNT; i++)
	{
		ImVec2 rp = rowPos(i);
		ImVec2 rs = rowSize();

		renderer->drawRect(rp, rp + rs,
			m_iPressedRow == i ? ImColor(255, 255, 255, 48) : ImColor(255, 255, 255, 16),
			true, 1.0f, pUI->ScaleY(18.0f));

		float textY = (rs.y - font) * 0.5f;
		renderer->drawText(rp + ImVec2(pUI->ScaleX(28.0f), textY),
			ImColor(245, 248, 255, 255), captions[i], false, font);

		const char* chevron = ">";
		ImVec2 chevronSize = renderer->calculateTextSize(chevron, font);
		renderer->drawText(rp + ImVec2(rs.x - chevronSize.x - pUI->ScaleX(28.0f), textY),
			ImColor(150, 175, 220, 200), chevron, false, font);
	}

	/* footer */
	std::string version = std::string("version ") + SRP_MOBILE_VERSION;
	float footerFont = pUI->ScaleY(26.0f);
	ImVec2 versionSize = renderer->calculateTextSize(version, footerFont);
	renderer->drawText(p + ImVec2(s.x - versionSize.x - pUI->ScaleX(36.0f),
		s.y - pUI->ScaleY(48.0f)),
		ImColor(140, 165, 205, 190), version, false, footerFont);
}