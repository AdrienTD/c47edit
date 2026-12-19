#pragma once

#include "../gameobj.h"
#include "../PathfinderInfo.h"

#include <functional>

struct EditorState
{
	GameObject* selobj = nullptr;
	GameObject* nextobjtosel = nullptr;
	std::function<void()> deferredCommand;

	bool wndShowTextures = false;
	bool wndShowSounds = false;
	bool wndShowAudioObjects = false;
	bool wndShowZDefines = false;
	bool wndShowPathfinderInfo = false;

	GORef pathfinderObject;
	PfInfo pfInfo;
	bool renderPfInfo = false;
};