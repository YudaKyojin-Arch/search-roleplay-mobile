#pragma once

/* In-game pause menu: a translucent panel over the live game world.
   Overlay only - the game keeps running and the player stays connected. */
class PauseMenu : public Widget
{
public:
	PauseMenu();

	void open();
	void close();
	void toggle();

	virtual void draw(ImGuiRenderer* renderer) override;
	virtual void touchEvent(const ImVec2& pos, TouchType type) override;

private:
	enum Page
	{
		PAGE_HOME = 0,
		PAGE_MAP,
		PAGE_SETTINGS
	};

	ImVec2 panelPos();
	ImVec2 panelSize();
	ImVec2 rowPos(int index);
	ImVec2 rowSize();

	int pageRowCount();
	int hitTest(const ImVec2& pos, int rows);
	void activate(int row);
	void openPage(Page page);

	void drawHeader(ImGuiRenderer* renderer, const char* title);
	void drawRow(ImGuiRenderer* renderer, int index, const char* caption, const char* value);
	void drawFooter(ImGuiRenderer* renderer);
	void drawHome(ImGuiRenderer* renderer);
	void drawSettings(ImGuiRenderer* renderer);
	void drawMap(ImGuiRenderer* renderer);

	Page m_page;
	int m_iPressedRow;
};