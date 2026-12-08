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

	/* hands the saved volumes to the engine; the engine builds and resets its
	   audio mix while the game starts, so this runs after that */
	void applyAudio();

	/* map page with the finger id. The generic touch router only carries a
	   point and a pinch needs to know which finger moved, so the touch hook
	   feeds this one directly. It ignores everything unless the map is open. */
	void mapTouch(int id, TouchType type, const ImVec2& pos);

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
	void activate(int row, const ImVec2& pos);
	void openPage(Page page);

	void drawHeader(ImGuiRenderer* renderer, const char* title);
	void drawRow(ImGuiRenderer* renderer, int index, const char* caption, const char* value);
	void drawSliderRow(ImGuiRenderer* renderer, int index, const char* caption, int percent);
	void drawFooter(ImGuiRenderer* renderer);
	void drawHome(ImGuiRenderer* renderer);
	void drawSettings(ImGuiRenderer* renderer);
	void drawMap(ImGuiRenderer* renderer);

	/* map page geometry; the view itself is the engine's front end state */
	void mapZoomButtons(ImVec2& plus, ImVec2& minus, float& box);
	void mapBackButton(ImVec2& pos, ImVec2& box);
	void mapPan(const ImVec2& delta);
	void mapScaleZoom(float factor);
	void clampMapCentre();

	Page m_page;
	int m_iPressedRow;

	ImVec2 m_mapLast;

	/* two finger slots for the pinch. Each slot remembers the button it landed
	   on, and m_mapDragSlot says which finger currently pans the map (-1 none). */
	ImVec2 m_mapFinger[2];
	bool m_mapDown[2];
	int m_mapButton[2];
	int m_mapDragSlot;
	float m_mapPinch;
};