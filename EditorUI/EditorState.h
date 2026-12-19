#pragma once

#include "../gameobj.h"

#include <functional>

struct EditorState
{
	GameObject* selobj = nullptr;
	GameObject* nextobjtosel = nullptr;
	std::function<void()> deferredCommand;
};