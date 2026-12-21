#pragma once

#include <RmlUi/Core/Types.h>

#include <chrono>
#include <cstdint>

namespace Rml
{
class DataModelConstructor;
class ElementDocument;
} // namespace Rml

namespace UI::Diagnostics
{
struct DiagnosticsModel;
}

namespace VeyloraModules::FpsHud
{
bool ShouldShow(bool rawShown);
bool ConsumeCollapsedChanged();
void RecordExperienceGain(std::int64_t gained);
void BindModel(Rml::DataModelConstructor& constructor, UI::Diagnostics::DiagnosticsModel& model);
void UpdateMetrics(UI::Diagnostics::DiagnosticsModel& model, std::chrono::steady_clock::time_point now);
bool ConsumeDirty();
void ApplyPositionAndDrag(Rml::ElementDocument* doc, const UI::Diagnostics::DiagnosticsModel& model);
void Reset();
} // namespace VeyloraModules::FpsHud
