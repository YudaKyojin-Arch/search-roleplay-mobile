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
	ImVec2 panelPos();
	ImVec2 panelSize();
	ImVec2 rowPos(int index);
	ImVec2 rowSize();

	int hitTest(const ImVec2& pos);
	void activate(int row);

	int m_iPressedRow;
};