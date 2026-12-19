#pragma once

#include "EditorState.h"
#include "../classInfo.h"
#include "../gameobj.h"

void IGDBLList(EditorState& editor, DBLList& dbl, const std::vector<ClassInfo::ObjectMember>& members, const std::vector<ClassInfo::ObjectComponent>* components = nullptr);
