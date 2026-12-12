#include "TimelineComponent.h"

#include <cmath>

#include "daw/DawText.h"
#include "ui/components/AmberTheme.h"
#include "ui/components/Icons.h"

namespace nam::ui
{
namespace
{
using Theme = AmberTheme;
using daw::text;

constexpr float edgeZone = 7.0f;
constexpr float fadeHandleZone = 12.0f;
constexpr double minimumZoom = 2.0;      // samples per pixel
constexpr double maximumZoom = 40000.0;

struct ClipboardEntry
{
    daw::Clip clip;
    int trackOffset = 0;
    juce::int64 relativeStart = 0;
};
std::vector<ClipboardEntry>& clipboard()
{
    static std::vector<ClipboardEntry> entries;
    return entries;
}

juce::String percent(double ratio)
{
    const auto value = ratio * 100.0;
    return juce::String(value, std::abs(value - std::round(value)) < 0.05 ? 0 : 1) + "%";
}
} // namespace

TimelineComponent::TimelineComponent(daw::ArrangementController& c) : controller(c)
{
    setWantsKeyboardFocus(true);
    setRepaintsOnMouseActivity(false);
}

//==============================================================================
juce::int64 TimelineComponent::xToSample(float x) const noexcept
{
    return std::max<juce::int64>(0, static_cast<juce::int64>(std::llround(xToSampleExact(x))));
}

int TimelineComponent::trackAt(int y) const noexcept
{
    if (y < rulerHeight)
        return -1;
    const auto index = (y - rulerHeight + verticalOffset) / laneHeight;
    return index < static_cast<int>(controller.state().tracks.size()) ? index : static_cast<int>(controller.state().tracks.size());
}

juce::Rectangle<float> TimelineComponent::clipBounds(const daw::Clip& clip, int track) const noexcept
{
    const auto x0 = sampleToX(static_cast<double>(clip.start));
    const auto x1 = sampleToX(static_cast<double>(clip.end()));
    return { x0, static_cast<float>(laneTop(track) + 3), std::max(2.0f, x1 - x0), static_cast<float>(laneHeight - 6) };
}

TimelineComponent::Hit TimelineComponent::hitTest(juce::Point<float> point) const
{
    Hit hit;
    hit.track = trackAt(static_cast<int>(point.y));
    const auto& tracks = controller.state().tracks;
    if (hit.track < 0 || hit.track >= static_cast<int>(tracks.size()))
        return hit;
    for (const auto& clip : tracks[static_cast<size_t>(hit.track)].clips)
    {
        const auto bounds = clipBounds(clip, hit.track);
        if (! bounds.expanded(1.0f, 0.0f).contains(point))
            continue;
        hit.clip = &clip;
        const auto fadeInX = bounds.getX() + static_cast<float>(static_cast<double>(clip.fadeIn) / zoom);
        const auto fadeOutX = bounds.getRight() - static_cast<float>(static_cast<double>(clip.fadeOut) / zoom);
        const auto inHandleRow = point.y < bounds.getY() + fadeHandleZone;
        if (currentTool == Tool::pointer && hasRepeatHandle(bounds) && repeatHandle(bounds).expanded(1.0f).contains(point))
            hit.zone = Zone::repeat;
        else if (inHandleRow && std::abs(point.x - fadeInX) < 6.0f && bounds.getWidth() > 30.0f)
            hit.zone = Zone::fadeIn;
        else if (inHandleRow && std::abs(point.x - fadeOutX) < 6.0f && bounds.getWidth() > 30.0f)
            hit.zone = Zone::fadeOut;
        else if (point.x < bounds.getX() + edgeZone && bounds.getWidth() > 3 * edgeZone)
            hit.zone = Zone::leftEdge;
        else if (point.x > bounds.getRight() - edgeZone && bounds.getWidth() > 3 * edgeZone)
            hit.zone = Zone::rightEdge;
        else
            hit.zone = Zone::body;
        return hit;
    }
    return hit;
}

juce::int64 TimelineComponent::snap(juce::int64 position, const juce::ModifierKeys& mods) const
{
    // Alt temporarily disables the grid.
    if (mods.isAltDown() || snapBars <= 0.0)
        return std::max<juce::int64>(0, position);
    return std::max<juce::int64>(0, controller.grid().snap(position, snapBars));
}

double TimelineComponent::gridStepBars() const
{
    const auto bar = controller.grid().samplesPerBar();
    auto step = snapBars > 0.0 ? snapBars : 0.25;
    while (step * bar / zoom < 9.0)
        step *= 2.0;
    while (step * bar / zoom > 90.0 && step > 1.0 / 32.0)
        step *= 0.5;
    return step;
}

int TimelineComponent::contentHeight() const
{
    return static_cast<int>(controller.state().tracks.size()) * laneHeight + laneHeight;
}

double TimelineComponent::contentLengthSamples() const
{
    const auto& state = controller.state();
    const auto end = std::max<double>(static_cast<double>(state.endSample()), static_cast<double>(controller.engine().position()));
    return end + controller.grid().samplesPerBar() * 8.0;
}

//==============================================================================
void TimelineComponent::setTool(Tool newTool)
{
    currentTool = newTool;
    setMouseCursor(newTool == Tool::split ? juce::MouseCursor::IBeamCursor : juce::MouseCursor::NormalCursor);
}

void TimelineComponent::zoomBy(double factor, float anchorX)
{
    const auto anchor = xToSampleExact(anchorX);
    zoom = juce::jlimit(minimumZoom, maximumZoom, zoom * factor);
    firstSample = std::max(0.0, anchor - static_cast<double>(anchorX) * zoom);
    notifyView();
}

void TimelineComponent::zoomToFit()
{
    const auto end = std::max<double>(static_cast<double>(controller.state().endSample()), controller.grid().samplesPerBar() * 8.0);
    zoom = juce::jlimit(minimumZoom, maximumZoom, end * 1.05 / std::max(100, getWidth()));
    firstSample = 0.0;
    notifyView();
}

void TimelineComponent::setTrackHeight(int height)
{
    laneHeight = juce::jlimit(44, 260, height);
    setScrollY(verticalOffset);
}

void TimelineComponent::setScrollY(int value)
{
    verticalOffset = juce::jlimit(0, std::max(0, contentHeight() - (getHeight() - rulerHeight)), value);
    notifyView();
}

void TimelineComponent::setViewStart(double sample)
{
    firstSample = std::max(0.0, sample);
    notifyView();
}

void TimelineComponent::notifyView()
{
    repaint();
    if (onViewChanged)
        onViewChanged();
}

void TimelineComponent::followPlayhead()
{
    if (drag != Drag::none || ! controller.engine().isPlaying())
        return;
    const auto x = sampleToX(static_cast<double>(controller.engine().position()));
    if (x > static_cast<float>(getWidth()) * 0.92f || x < 0.0f)
        setViewStart(static_cast<double>(controller.engine().position()) - getWidth() * 0.08 * zoom);
}

void TimelineComponent::stateChanged()
{
    const auto& state = controller.state();
    selection.removeIf([&](const juce::Uuid& id) { return state.findClip(id) == nullptr; });
    currentTrack = juce::jlimit(0, std::max(0, static_cast<int>(state.tracks.size()) - 1), currentTrack);
    repaint();
}

//==============================================================================
void TimelineComponent::selectTrack(int index)
{
    currentTrack = juce::jlimit(0, std::max(0, static_cast<int>(controller.state().tracks.size()) - 1), index);
    if (onSelectionChanged) onSelectionChanged();
    repaint();
}

void TimelineComponent::selectAll()
{
    selection.clear();
    for (const auto& track : controller.state().tracks)
        for (const auto& clip : track.clips)
            selection.add(clip.id);
    repaint();
}

void TimelineComponent::splitAtPlayhead()
{
    const auto at = controller.engine().position();
    std::vector<juce::Uuid> targets;
    for (size_t index = 0; index < controller.state().tracks.size(); ++index)
        for (const auto& clip : controller.state().tracks[index].clips)
            if (at > clip.start && at < clip.end() && (isSelected(clip.id) || (selection.isEmpty() && static_cast<int>(index) == currentTrack)))
                targets.push_back(clip.id);
    if (targets.empty())
        return;
    controller.perform("Teilen", [&](daw::ArrangementState& state)
    {
        for (const auto& id : targets)
            if (const auto right = daw::edit::split(state, id, at))
                selection.addIfNotAlreadyThere(*right);
    });
}

void TimelineComponent::deleteSelection()
{
    if (selection.isEmpty())
        return;
    const auto ids = selection;
    controller.perform(text("Löschen"), [&](daw::ArrangementState& state)
    {
        for (const auto& id : ids)
            daw::edit::remove(state, id);
    });
    selection.clear();
}

void TimelineComponent::copySelection()
{
    auto& entries = clipboard();
    entries.clear();
    juce::int64 first = std::numeric_limits<juce::int64>::max();
    int firstTrack = std::numeric_limits<int>::max();
    for (const auto& id : selection)
    {
        int track = -1;
        if (const auto* clip = controller.state().findClip(id, &track))
        {
            first = std::min(first, clip->start);
            firstTrack = std::min(firstTrack, track);
            entries.push_back({ *clip, track, clip->start });
        }
    }
    for (auto& entry : entries)
    {
        entry.trackOffset -= firstTrack;
        entry.relativeStart -= first;
    }
}

void TimelineComponent::cutSelection()
{
    copySelection();
    deleteSelection();
}

void TimelineComponent::paste()
{
    const auto& entries = clipboard();
    if (entries.empty())
        return;
    const auto at = controller.engine().position();
    juce::Array<juce::Uuid> pasted;
    controller.perform(text("Einfügen"), [&](daw::ArrangementState& state)
    {
        for (const auto& entry : entries)
        {
            const auto track = currentTrack + entry.trackOffset;
            if (track >= static_cast<int>(state.tracks.size()))
                continue;
            auto clip = entry.clip;
            clip.start = at + entry.relativeStart;
            pasted.add(daw::edit::insert(state, std::move(clip), track));
        }
    });
    selection = pasted;
    repaint();
}

void TimelineComponent::duplicateSelection()
{
    if (selection.isEmpty())
        return;
    juce::int64 first = std::numeric_limits<juce::int64>::max(), last = 0;
    for (const auto& id : selection)
        if (const auto* clip = controller.state().findClip(id))
        {
            first = std::min(first, clip->start);
            last = std::max(last, clip->end());
        }
    const auto shift = last - first;
    juce::Array<juce::Uuid> copies;
    const auto ids = selection;
    controller.perform("Duplizieren", [&](daw::ArrangementState& state)
    {
        for (const auto& id : ids)
        {
            int track = -1;
            if (const auto* clip = state.findClip(id, &track))
            {
                auto copy = *clip;
                copy.start += shift;
                copies.add(daw::edit::insert(state, std::move(copy), track));
            }
        }
    });
    selection = copies;
    repaint();
}

//==============================================================================
void TimelineComponent::paint(juce::Graphics& g)
{
    const auto& state = controller.state();
    g.fillAll(juce::Colour(0xff151312));
    auto lanes = getLocalBounds().withTrimmedTop(rulerHeight);
    {
        juce::Graphics::ScopedSaveState save(g);
        g.reduceClipRegion(lanes);
        for (size_t index = 0; index < state.tracks.size(); ++index)
        {
            const auto top = laneTop(static_cast<int>(index));
            if (top > getHeight() || top + laneHeight < rulerHeight)
                continue;
            const auto lane = juce::Rectangle<int>(0, top, getWidth(), laneHeight);
            g.setColour(static_cast<int>(index) == currentTrack ? juce::Colour(0xff26221d) : (index % 2 == 0 ? juce::Colour(0xff1c1a17) : juce::Colour(0xff191715)));
            g.fillRect(lane);
            if (state.tracks[index].armed)
            {
                g.setColour(Theme::danger().withAlpha(0.06f));
                g.fillRect(lane);
            }
            if (const auto& track = state.tracks[index]; track.isReturn())
            {
                // Return tracks hold no clips: they play what the other tracks send.
                g.setColour(track.colour.withAlpha(0.07f));
                g.fillRect(lane);
                g.setColour(track.colour.withAlpha(0.55f));
                g.setFont(juce::FontOptions(13.0f, juce::Font::bold));
                g.drawText(text("Return ") + daw::returnName(track.returnSlot) + text(" · spielt, was die Spuren per SEND schicken (keine Clips)"),
                           lane.reduced(12, 0), juce::Justification::centredLeft);
            }
            g.setColour(juce::Colours::black.withAlpha(0.4f));
            g.drawHorizontalLine(lane.getBottom() - 1, 0.0f, static_cast<float>(getWidth()));
        }
        paintGrid(g, lanes);

        for (size_t index = 0; index < state.tracks.size(); ++index)
        {
            const auto top = laneTop(static_cast<int>(index));
            if (top > getHeight() || top + laneHeight < rulerHeight)
                continue;
            for (const auto& clip : state.tracks[index].clips)
            {
                const auto bounds = clipBounds(clip, static_cast<int>(index));
                if (bounds.getRight() < 0.0f || bounds.getX() > static_cast<float>(getWidth()))
                    continue;
                paintClip(g, clip, static_cast<int>(index), state.tracks[index]);
            }
            // Frozen (or freezing) tracks: an icy veil over the content.
            const auto& track = state.tracks[index];
            const auto isFreezing = controller.isFreezing(track.id);
            if ((isFreezing || track.isFrozen(state)) && ! track.clips.empty())
            {
                const auto x0 = std::max(0.0f, sampleToX(static_cast<double>(track.clips.front().start)));
                const auto x1 = std::min(static_cast<float>(getWidth()), sampleToX(static_cast<double>(track.contentEnd())));
                const auto veil = juce::Rectangle<float>(x0, static_cast<float>(top + 2), std::max(0.0f, x1 - x0), static_cast<float>(laneHeight - 4));
                g.setColour(juce::Colour(0xff9fd8ff).withAlpha(isFreezing ? 0.10f : 0.16f));
                g.fillRect(veil);
                g.setColour(juce::Colour(0xff9fd8ff).withAlpha(0.8f));
                g.setFont(juce::FontOptions(12.0f, juce::Font::bold));
                g.drawText(isFreezing ? text("wird eingefroren …") : text("❄ eingefroren"),
                           veil.reduced(6.0f, 3.0f).removeFromBottom(14.0f), juce::Justification::bottomLeft);
            }
        }

        // The loop: what lies outside steps back, its ends run down through the tracks.
        if (state.loopEnabled && state.hasLoop())
        {
            const auto x0 = sampleToX(static_cast<double>(state.loopStart));
            const auto x1 = sampleToX(static_cast<double>(state.loopEnd));
            const auto top = static_cast<float>(rulerHeight), height = static_cast<float>(getHeight() - rulerHeight);
            g.setColour(juce::Colours::black.withAlpha(0.28f));
            if (x0 > 0.0f)
                g.fillRect(juce::Rectangle<float>(0.0f, top, x0, height));
            if (x1 < static_cast<float>(getWidth()))
                g.fillRect(juce::Rectangle<float>(std::max(0.0f, x1), top, static_cast<float>(getWidth()) - std::max(0.0f, x1), height));
            g.setColour(Theme::amber().withAlpha(0.55f));
            for (const auto x : { x0, x1 })
                g.fillRect(juce::Rectangle<float>(std::round(x) - 0.5f, top, 1.0f, height));
        }

        // Growing take while recording.
        auto& engine = controller.engine();
        if (engine.isRecording() && engine.punchInPosition() != daw::ArrangementEngine::punchAtNextBlock && engine.position() > engine.punchInPosition())
        {
            const auto x0 = sampleToX(static_cast<double>(engine.punchInPosition()));
            const auto x1 = sampleToX(static_cast<double>(engine.position()));
            for (size_t index = 0; index < state.tracks.size(); ++index)
                if (state.tracks[index].armed)
                {
                    const auto area = juce::Rectangle<float>(x0, static_cast<float>(laneTop(static_cast<int>(index)) + 3), x1 - x0, static_cast<float>(laneHeight - 6));
                    g.setColour(Theme::danger().withAlpha(0.35f));
                    AmberTheme::fillRounded(g, area, 4.0f);
                    g.setColour(Theme::danger());
                    AmberTheme::strokeRounded(g, area, 4.0f, 1.2f);
                    g.setColour(juce::Colours::white);
                    g.setFont(juce::FontOptions(12.0f, juce::Font::bold));
                    g.drawText(controller.isRecordingFree() ? text("REC · freies Tempo") : juce::String("REC"),
                               area.reduced(6.0f, 2.0f).removeFromTop(14.0f), juce::Justification::topLeft);
                }
        }

        // Empty project: say how to get started instead of showing an empty grid.
        if (state.endSample() == 0 && ! controller.engine().isRecording())
        {
            const auto below = laneTop(static_cast<int>(state.tracks.size()));
            auto area = juce::Rectangle<int>(0, std::max(below, rulerHeight) + 24, getWidth(), 120);
            if (area.getBottom() > getHeight())
                area = getLocalBounds().withTrimmedTop(rulerHeight).withSizeKeepingCentre(getWidth(), 120);
            g.setColour(Theme::subduedText().withAlpha(0.85f));
            g.setFont(juce::FontOptions(16.0f, juce::Font::bold));
            g.drawText(text("Noch keine Aufnahmen"), area.removeFromTop(26), juce::Justification::centred);
            g.setFont(juce::FontOptions(14.0f));
            // Free tempo: the first thing to know is that no click and no tempo are needed.
            g.drawFittedText((controller.isTempoFree()
                                  ? text("REC drücken (F9) und losspielen – ohne Klick richten sich Tempo und Takte nach deinem ersten Loop.\n")
                                  : text("Spur scharf schalten (●) und REC drücken (F9) · "))
                                 + text("Audio- oder Videodateien hierher ziehen · "
                                        "+ Spur → Drum-Spur für den Drumcomputer · F1 zeigt alle Tastenkürzel"),
                             area.reduced(40, 0), juce::Justification::centredTop, 4, 1.0f);
        }

        if (drag == Drag::marquee)
        {
            g.setColour(Theme::amber().withAlpha(0.12f));
            g.fillRect(marquee);
            g.setColour(Theme::amber());
            g.drawRect(marquee, 1.0f);
        }

        // Repeating a clip: how many copies the drag makes, at the mouse.
        if (drag == Drag::repeat && dragMoved)
        {
            const auto label = repeatCount > 0 ? juce::String(juce::CharPointer_UTF8("\xc3\x97")) + juce::String(repeatCount + 1)
                                               : text("nach rechts ziehen");
            g.setFont(juce::FontOptions(12.5f, juce::Font::bold));
            const auto width = static_cast<float>(juce::GlyphArrangement::getStringWidthInt(g.getCurrentFont(), label)) + 14.0f;
            const auto bubble = juce::Rectangle<float>(hoverX + 14.0f, mouseDownPosition.y - 24.0f, width, 20.0f)
                                    .constrainedWithin(getLocalBounds().toFloat().withTrimmedTop(static_cast<float>(rulerHeight)));
            g.setColour(Theme::amber());
            AmberTheme::fillRounded(g, bubble, 5.0f);
            g.setColour(Theme::onText());
            g.drawText(label, bubble, juce::Justification::centred, false);
        }

        if (dropTrack > -2)
        {
            g.setColour(Theme::amberBright());
            g.drawVerticalLine(static_cast<int>(dropX), static_cast<float>(rulerHeight), static_cast<float>(getHeight()));
            const auto y = dropTrack >= 0 && dropTrack < static_cast<int>(state.tracks.size()) ? laneTop(dropTrack) : laneTop(static_cast<int>(state.tracks.size()));
            g.setColour(Theme::amber().withAlpha(0.15f));
            g.fillRect(juce::Rectangle<float>(dropX, static_cast<float>(y), static_cast<float>(getWidth()) - dropX, static_cast<float>(laneHeight)));
        }
    }

    paintRuler(g);

    const auto playX = sampleToX(static_cast<double>(controller.engine().position()));
    if (playX >= 0.0f && playX <= static_cast<float>(getWidth()))
    {
        g.setColour(controller.engine().isRecording() ? Theme::danger() : Theme::amberBright());
        g.drawLine(playX, 0.0f, playX, static_cast<float>(getHeight()), 1.4f);
        juce::Path head;
        head.addTriangle(playX - 6.0f, static_cast<float>(rulerHeight) - 10.0f, playX + 6.0f, static_cast<float>(rulerHeight) - 10.0f, playX, static_cast<float>(rulerHeight));
        g.fillPath(head);
    }
}

void TimelineComponent::paintGrid(juce::Graphics& g, juce::Rectangle<int> lanes)
{
    const auto grid = controller.grid();
    const auto step = gridStepBars() * grid.samplesPerBar();
    const auto bar = grid.samplesPerBar();
    auto index = std::floor(firstSample / step);
    for (auto position = index * step; position <= xToSampleExact(static_cast<float>(getWidth())); position += step)
    {
        const auto x = sampleToX(position);
        const auto barPhase = std::fmod(position, bar);
        const auto isBar = barPhase < 0.5 || bar - barPhase < 0.5;
        g.setColour(juce::Colours::white.withAlpha(isBar ? 0.09f : 0.035f));
        g.drawVerticalLine(static_cast<int>(std::round(x)), static_cast<float>(lanes.getY()), static_cast<float>(lanes.getBottom()));
    }
}

void TimelineComponent::paintRuler(juce::Graphics& g)
{
    const auto& state = controller.state();
    const auto grid = controller.grid();
    auto ruler = getLocalBounds().removeFromTop(rulerHeight);
    g.setColour(juce::Colour(0xff23201c));
    g.fillRect(ruler);
    ruler.removeFromTop(loopLaneHeight);
    paintLoopLane(g);

    const auto bar = grid.samplesPerBar();
    const auto pixelsPerBar = bar / zoom;
    auto labelEvery = 1;
    while (pixelsPerBar * labelEvery < 38.0)
        labelEvery *= 2;
    g.setFont(juce::FontOptions(12.0f));
    const auto firstBar = static_cast<int>(std::floor(firstSample / bar));
    for (auto number = firstBar; static_cast<double>(number) * bar <= xToSampleExact(static_cast<float>(getWidth())); ++number)
    {
        const auto x = sampleToX(static_cast<double>(number) * bar);
        const auto labelled = number % labelEvery == 0;
        g.setColour(Theme::subduedText().withAlpha(labelled ? 0.8f : 0.3f));
        g.drawVerticalLine(static_cast<int>(std::round(x)), static_cast<float>(ruler.getY() + (labelled ? 2 : 14)), static_cast<float>(ruler.getBottom()));
        if (labelled)
            g.drawText(juce::String(number + 1), static_cast<int>(x) + 4, ruler.getY() + 3, 40, 14, juce::Justification::left);
        if (pixelsPerBar > 60.0)
            for (int beat = 1; beat < grid.beatsPerBar; ++beat)
            {
                const auto bx = sampleToX(static_cast<double>(number) * bar + beat * grid.samplesPerBeat());
                g.setColour(Theme::subduedText().withAlpha(0.25f));
                g.drawVerticalLine(static_cast<int>(std::round(bx)), static_cast<float>(ruler.getBottom() - 6), static_cast<float>(ruler.getBottom()));
            }
    }
    g.setColour(juce::Colours::black.withAlpha(0.5f));
    g.drawHorizontalLine(rulerHeight - 1, 0.0f, static_cast<float>(getWidth()));
}

void TimelineComponent::paintLoopLane(juce::Graphics& g)
{
    const auto& state = controller.state();
    const auto lane = getLocalBounds().removeFromTop(loopLaneHeight).toFloat();
    g.setColour(juce::Colour(0xff1a1815));
    g.fillRect(lane);
    g.setColour(juce::Colours::black.withAlpha(0.35f));
    g.fillRect(lane.withTop(lane.getBottom() - 1.0f));
    const auto hovered = loopHover != LoopPart::none && drag == Drag::none;

    if (! state.hasLoop())
    {
        // Nothing set yet: say what the lane is for, where the mouse is.
        if (hovered)
        {
            g.setColour(Theme::subduedText());
            g.setFont(juce::FontOptions(11.5f));
            g.drawText(text("ziehen = Loop-Bereich · Doppelklick = Songteil oder Takt"),
                       lane.withLeft(hoverX + 12.0f).toNearestInt(), juce::Justification::centredLeft, false);
        }
        return;
    }

    const auto x0 = sampleToX(static_cast<double>(state.loopStart));
    const auto x1 = sampleToX(static_cast<double>(state.loopEnd));
    const auto bar = juce::Rectangle<float>(x0, 2.0f, std::max(3.0f, x1 - x0), lane.getHeight() - 5.0f);
    const auto on = state.loopEnabled;
    const auto lit = hovered && loopHover != LoopPart::lane;
    if (on)
    {
        g.setColour(lit ? Theme::amberBright() : Theme::amber());
        AmberTheme::fillRounded(g, bar, 3.5f);
    }
    else
    {
        // Switched off: the range stays as an outline, ready to be switched on again.
        g.setColour(Theme::control().brighter(lit ? 0.25f : 0.05f));
        AmberTheme::fillRounded(g, bar, 3.5f);
        g.setColour(Theme::subduedText().withAlpha(lit ? 0.9f : 0.55f));
        AmberTheme::strokeRounded(g, bar.reduced(0.5f), 3.5f, 1.0f);
    }
    // Grips at both ends: drag them to change start or end alone.
    if (bar.getWidth() > 18.0f)
        for (const auto part : { LoopPart::start, LoopPart::end })
        {
            const auto x = part == LoopPart::start ? bar.getX() + 3.0f : bar.getRight() - 6.0f;
            const auto active = hovered && loopHover == part;
            g.setColour(on ? juce::Colours::black.withAlpha(active ? 0.85f : 0.4f) : Theme::subduedText().withAlpha(active ? 1.0f : 0.6f));
            for (const auto offset : { 0.0f, 2.5f })
                g.fillRect(juce::Rectangle<float>(x + offset, bar.getY() + 3.0f, active ? 1.5f : 1.0f, bar.getHeight() - 6.0f));
        }
    // Its length, so that bars need not be counted in the ruler.
    auto label = barsText(controller.grid(), state.loopEnd - state.loopStart);
    if (! on)
        label = text("Loop aus · ") + label;
    g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
    const auto visible = bar.getIntersection(lane.reduced(2.0f, 0.0f)).reduced(11.0f, 0.0f);
    if (visible.getWidth() >= static_cast<float>(juce::GlyphArrangement::getStringWidthInt(g.getCurrentFont(), label)))
    {
        g.setColour(on ? Theme::onText() : Theme::subduedText());
        g.drawText(label, visible, juce::Justification::centred, false);
    }
}

void TimelineComponent::paintClip(juce::Graphics& g, const daw::Clip& clip, int track, const daw::Track& owner)
{
    const auto bounds = clipBounds(clip, track);
    const auto selected = isSelected(clip.id);
    const auto colour = owner.colour;
    g.setColour(colour.withMultipliedBrightness(0.32f).withAlpha(0.95f));
    AmberTheme::fillRounded(g, bounds, 4.0f);
    auto header = bounds.withHeight(std::min(16.0f, bounds.getHeight()));
    g.setColour(colour.withAlpha(selected ? 0.95f : 0.7f));
    AmberTheme::fillRounded(g, header, 4.0f);

    if (clip.isPattern() && bounds.getHeight() > 24.0f)
        paintPattern(g, clip, owner, bounds.withTrimmedTop(header.getHeight()).reduced(0.0f, 2.0f));
    if (clip.isMidi() && bounds.getHeight() > 24.0f)
        paintMidi(g, clip, owner, bounds.withTrimmedTop(header.getHeight()).reduced(0.0f, 3.0f));

    // Waveform from the original peaks, mapped through offset and stretch.
    if (clip.source != nullptr && bounds.getHeight() > 24.0f)
    {
        const auto waveArea = bounds.withTrimmedTop(header.getHeight()).reduced(0.0f, 2.0f);
        const auto centre = waveArea.getCentreY();
        const auto half = waveArea.getHeight() * 0.5f;
        const auto gain = juce::Decibels::decibelsToGain(clip.gainDb);
        g.setColour(colour.brighter(0.5f).withAlpha(0.85f));
        const auto left = std::max(0, static_cast<int>(std::floor(bounds.getX())));
        const auto right = std::min(getWidth(), static_cast<int>(std::ceil(bounds.getRight())));
        juce::RectangleList<float> columns;
        for (int x = left; x < right; ++x)
        {
            const auto t0 = static_cast<juce::int64>(xToSampleExact(static_cast<float>(x)));
            const auto t1 = static_cast<juce::int64>(xToSampleExact(static_cast<float>(x + 1)));
            const auto from = std::max(clip.start, t0);
            const auto to = std::min(clip.end(), t1);
            if (to <= from)
                continue;
            auto peak = clip.source->peakBetween(clip.sourcePositionAt(from), clip.sourcePositionAt(to)) * gain;
            const auto local = from - clip.start;
            if (clip.fadeIn > 0 && local < clip.fadeIn)
                peak *= static_cast<float>(local) / static_cast<float>(clip.fadeIn);
            if (clip.fadeOut > 0 && clip.end() - from < clip.fadeOut)
                peak *= static_cast<float>(clip.end() - from) / static_cast<float>(clip.fadeOut);
            const auto height = std::max(0.5f, std::min(1.0f, peak) * half);
            columns.addWithoutMerging({ static_cast<float>(x), centre - height, 1.0f, height * 2.0f });
        }
        g.fillRectList(columns);
    }

    // Fades.
    g.setColour(juce::Colours::white.withAlpha(0.55f));
    const auto fadeInX = bounds.getX() + static_cast<float>(static_cast<double>(clip.fadeIn) / zoom);
    const auto fadeOutX = bounds.getRight() - static_cast<float>(static_cast<double>(clip.fadeOut) / zoom);
    if (clip.fadeIn > 0)
        g.drawLine(bounds.getX(), bounds.getBottom(), fadeInX, bounds.getY() + header.getHeight(), 1.2f);
    if (clip.fadeOut > 0)
        g.drawLine(fadeOutX, bounds.getY() + header.getHeight(), bounds.getRight(), bounds.getBottom(), 1.2f);
    if (selected && bounds.getWidth() > 30.0f)
    {
        g.setColour(juce::Colours::white);
        g.fillRect(juce::Rectangle<float>(5.0f, 5.0f).withCentre({ fadeInX, bounds.getY() + 5.0f }));
        g.fillRect(juce::Rectangle<float>(5.0f, 5.0f).withCentre({ fadeOutX, bounds.getY() + 5.0f }));
    }

    juce::String label = clip.isPattern() ? juce::String(juce::CharPointer_UTF8("\xe2\x96\xa6 ")) + clip.name
                       : clip.isMidi() ? text("♪ ") + clip.name : clip.name;
    if (std::abs(clip.stretchRatio - 1.0) > 1.0e-6)
        label << "  " << juce::String(juce::CharPointer_UTF8("\xe2\x86\x94 ")) << percent(clip.stretchRatio);
    if (std::abs(clip.pitchSemitones) > 1.0e-6)
        label << "  " << (clip.pitchSemitones > 0 ? "+" : "") << juce::String(clip.pitchSemitones, 1) << " st";
    if (std::abs(clip.gainDb) > 0.05f)
        label << "  " << juce::String(clip.gainDb, 1) << " dB";
    if (clip.source == nullptr && ! clip.isGenerated())
        label << text("  · lädt …");
    else if (controller.isRendering(clip))
        label << text("  · Rubber Band rechnet …");
    auto labelArea = header.reduced(5.0f, 0.0f);
    if (clip.hasTakes())
    {
        // "TAKE 3/5 v": click to choose another pass of the loop recording.
        const auto badge = takeBadge(bounds);
        labelArea.setRight(badge.getX() - 4.0f);
        g.setColour(juce::Colour(0xff1a140f).withAlpha(0.85f));
        AmberTheme::fillRounded(g, badge, 3.0f);
        g.setColour(colour.brighter(0.6f));
        g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
        g.drawText(text("TAKE ") + juce::String(clip.activeTake + 1) + "/" + juce::String(static_cast<int>(clip.takes.size())) + text(" ▾"),
                   badge, juce::Justification::centred, false);
    }
    g.setColour(juce::Colour(0xff1a140f));
    g.setFont(juce::FontOptions(12.5f, juce::Font::bold));
    g.drawText(label, labelArea, juce::Justification::centredLeft, true);

    // The repeat grip in the lower right corner: on the clip below the mouse and on selected ones.
    if (currentTool == Tool::pointer && hasRepeatHandle(bounds) && (selected || hoverClip == clip.id) && (drag == Drag::none || drag == Drag::repeat))
    {
        const auto handle = repeatHandle(bounds);
        const auto active = (hoverRepeat && hoverClip == clip.id) || (drag == Drag::repeat && dragClip == clip.id);
        g.setColour(active ? Theme::amber() : juce::Colour(0xff1a140f).withAlpha(0.8f));
        AmberTheme::fillRounded(g, handle, 3.5f);
        drawIcon(g, Icon::loop, handle.reduced(1.0f), active ? Theme::onText() : colour.brighter(0.8f));
        if (active && drag == Drag::none)
        {
            // Said where it is done: what the grip is for.
            const auto label = text("ziehen = wiederholen");
            g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
            const auto width = static_cast<float>(juce::GlyphArrangement::getStringWidthInt(g.getCurrentFont(), label)) + 12.0f;
            if (handle.getX() - width - 4.0f > bounds.getX())
            {
                const auto bubble = juce::Rectangle<float>(handle.getX() - width - 4.0f, handle.getY(), width, handle.getHeight());
                g.setColour(juce::Colour(0xff1a140f).withAlpha(0.9f));
                AmberTheme::fillRounded(g, bubble, 3.5f);
                g.setColour(Theme::amberBright());
                g.drawText(label, bubble, juce::Justification::centred, false);
            }
        }
    }

    g.setColour(selected ? Theme::amberBright() : juce::Colours::black.withAlpha(0.6f));
    AmberTheme::strokeRounded(g, bounds.reduced(0.5f), 4.0f, selected ? 1.8f : 1.0f);
}

void TimelineComponent::paintMidi(juce::Graphics& g, const daw::Clip& clip, const daw::Track& owner, juce::Rectangle<float> area)
{
    if (clip.notes == nullptr || clip.notes->empty())
        return;
    // The notes as small bars, scaled to the range of pitches in the clip.
    int low = 127, high = 0;
    for (const auto& note : *clip.notes)
    {
        low = std::min(low, note.pitch);
        high = std::max(high, note.pitch);
    }
    low = std::max(0, low - 2);
    high = std::min(127, high + 2);
    const auto rowHeight = std::min(6.0f, area.getHeight() / static_cast<float>(high - low + 1));
    const auto spb = controller.grid().samplesPerQuarter();
    const auto origin = static_cast<double>(clip.start) - clip.offset;
    juce::Graphics::ScopedSaveState save(g);
    g.reduceClipRegion(area.toNearestInt());
    g.setColour(owner.colour.brighter(0.5f).withAlpha(0.9f));
    const auto top = area.getCentreY() - rowHeight * static_cast<float>(high - low + 1) * 0.5f;
    for (const auto& note : *clip.notes)
    {
        const auto x0 = std::max(sampleToX(origin + note.start * spb), sampleToX(static_cast<double>(clip.start)));
        const auto x1 = std::min(sampleToX(origin + note.end() * spb), sampleToX(static_cast<double>(clip.end())));
        if (x1 <= x0)
            continue;
        const auto y = top + static_cast<float>(high - note.pitch) * rowHeight;
        g.fillRect(juce::Rectangle<float>(x0, y, std::max(1.5f, x1 - x0 - 1.0f), std::max(1.5f, rowHeight - 1.0f)));
    }
}

void TimelineComponent::paintPattern(juce::Graphics& g, const daw::Clip& clip, const daw::Track& owner, juce::Rectangle<float> area)
{
    if (! juce::isPositiveAndBelow(clip.pattern, static_cast<int>(owner.patterns.size())))
        return;
    const auto& pattern = owner.patterns[static_cast<size_t>(clip.pattern)];
    const auto grid = controller.grid();
    const auto step = grid.sampleRate * 60.0 / grid.bpm / 4.0;
    const auto patternLength = step * pattern.steps;
    const auto rowHeight = area.getHeight() / static_cast<float>(daw::numDrumLanes);
    const auto visibleFrom = std::max(static_cast<double>(clip.start), xToSampleExact(0.0f));
    const auto visibleTo = std::min(static_cast<double>(clip.end()), xToSampleExact(static_cast<float>(getWidth())));
    if (visibleTo <= visibleFrom || step / zoom < 1.5)
        return; // too far out: a hit per pixel would only be noise
    const auto firstCycle = static_cast<juce::int64>(std::floor((visibleFrom - static_cast<double>(clip.start) + clip.offset) / patternLength));
    const auto lastCycle = static_cast<juce::int64>(std::floor((visibleTo - static_cast<double>(clip.start) + clip.offset) / patternLength));
    const auto width = std::max(1.5f, static_cast<float>(step / zoom) - 1.0f);
    g.setColour(owner.colour.brighter(0.5f).withAlpha(0.85f));
    for (auto cycle = firstCycle; cycle <= lastCycle; ++cycle)
        for (int s = 0; s < pattern.steps; ++s)
        {
            const auto time = static_cast<double>(cycle) * patternLength + s * step + (s % 2 == 1 ? pattern.swing * step : 0.0);
            const auto position = static_cast<double>(clip.start) + time - clip.offset;
            if (position < static_cast<double>(clip.start) || position >= static_cast<double>(clip.end()))
                continue;
            const auto x = sampleToX(position);
            for (int lane = 0; lane < daw::numDrumLanes; ++lane)
                if (const auto velocity = pattern.velocity[static_cast<size_t>(lane)][static_cast<size_t>(s)]; velocity > 0)
                    g.fillRect(juce::Rectangle<float>(x, area.getY() + rowHeight * static_cast<float>(lane), width, std::max(1.0f, rowHeight - 1.0f))
                                   .withHeight(std::max(1.0f, (rowHeight - 1.0f) * (0.4f + 0.6f * static_cast<float>(velocity) / 127.0f))));
        }
}

//==============================================================================
TimelineComponent::LoopPart TimelineComponent::loopPartAt(juce::Point<float> point) const
{
    if (point.y < 0.0f || point.y >= static_cast<float>(loopLaneHeight))
        return LoopPart::none;
    const auto& state = controller.state();
    if (! state.hasLoop())
        return LoopPart::lane;
    const auto x0 = sampleToX(static_cast<double>(state.loopStart));
    const auto x1 = sampleToX(static_cast<double>(state.loopEnd));
    // On a very short loop the inner part stays for moving it.
    const auto grab = std::min(8.0f, (x1 - x0) / 3.0f);
    if (std::abs(point.x - x0) <= std::max(grab, 3.0f) && point.x < x0 + grab)
        return LoopPart::start;
    if (std::abs(point.x - x1) <= std::max(grab, 3.0f) && point.x > x1 - grab)
        return LoopPart::end;
    return point.x >= x0 && point.x <= x1 ? LoopPart::body : LoopPart::lane;
}

juce::Rectangle<float> TimelineComponent::repeatHandle(juce::Rectangle<float> bounds) const
{
    return { bounds.getRight() - 18.0f, bounds.getBottom() - 17.0f, 15.0f, 14.0f };
}

bool TimelineComponent::hasRepeatHandle(juce::Rectangle<float> bounds) const
{
    return bounds.getWidth() > 44.0f && bounds.getHeight() >= 36.0f;
}

void TimelineComponent::setHover(LoopPart part, const juce::Uuid& clip, bool onRepeatHandle, float x)
{
    const auto changed = part != loopHover || clip != hoverClip || onRepeatHandle != hoverRepeat
                      || (part == LoopPart::lane && ! controller.state().hasLoop() && std::abs(x - hoverX) > 2.0f);
    loopHover = part;
    hoverClip = clip;
    hoverRepeat = onRepeatHandle;
    hoverX = x;
    if (changed)
        repaint();
}

juce::String TimelineComponent::barsText(const daw::TimeGrid& grid, juce::int64 length)
{
    const auto bars = static_cast<double>(length) / grid.samplesPerBar();
    const auto whole = std::round(bars);
    if (std::abs(bars - whole) * grid.samplesPerBar() < 8.0) // whole bars but for rounding
        return juce::String(static_cast<int>(whole)) + text(whole == 1.0 ? " Takt" : " Takte");
    return juce::String(bars, std::abs(bars * 4.0 - std::round(bars * 4.0)) < 0.01 ? (std::abs(bars * 2.0 - std::round(bars * 2.0)) < 0.01 ? 1 : 2) : 2)
               .replaceCharacter('.', ',') + text(" Takte");
}

std::optional<std::pair<juce::int64, juce::int64>> TimelineComponent::partRangeAt(juce::int64 position) const
{
    const auto bar = controller.grid().samplesPerBar();
    const auto at = static_cast<int>(std::floor(static_cast<double>(position) / bar + 1.0e-6));
    for (const auto& part : controller.state().chordSections)
        if (at >= part.firstBar && at < part.firstBar + part.bars)
            return std::make_pair(static_cast<juce::int64>(std::llround(part.firstBar * bar)),
                                  static_cast<juce::int64>(std::llround((part.firstBar + part.bars) * bar)));
    return std::nullopt;
}

std::pair<juce::int64, juce::int64> TimelineComponent::suggestedLoop() const
{
    if (const auto selected = selectionRange())
        return *selected;
    // Nothing selected: where the playhead is, if it is in view, else where the view begins.
    const auto bar = controller.grid().samplesPerBar();
    const auto [viewFrom, viewTo] = visibleRange();
    const auto playhead = controller.engine().position();
    const auto at = playhead >= viewFrom && playhead < viewTo ? playhead : viewFrom + static_cast<juce::int64>(bar) - 1;
    if (const auto part = partRangeAt(at))
        return *part;
    const auto start = static_cast<juce::int64>(std::llround(std::floor(static_cast<double>(at) / bar + 1.0e-6) * bar));
    return { start, start + static_cast<juce::int64>(std::llround(bar * 4.0)) };
}

void TimelineComponent::loopSelection()
{
    const auto [start, end] = suggestedLoop();
    controller.setLoop(true, start, end);
    cue(LoopCue::ranged);
}

std::pair<juce::int64, juce::int64> TimelineComponent::visibleRange() const noexcept
{
    return { static_cast<juce::int64>(firstSample), static_cast<juce::int64>(firstSample + getWidth() * zoom) };
}

std::optional<std::pair<juce::int64, juce::int64>> TimelineComponent::selectionRange() const
{
    std::optional<std::pair<juce::int64, juce::int64>> range;
    for (const auto& id : selection)
        if (const auto* clip = controller.state().findClip(id))
        {
            const auto start = clip->start, end = clip->start + clip->length;
            range = range ? std::make_pair(std::min(range->first, start), std::max(range->second, end)) : std::make_pair(start, end);
        }
    return range;
}

void TimelineComponent::mouseMove(const juce::MouseEvent& event)
{
    if (event.y < rulerHeight)
    {
        const auto part = loopPartAt(event.position);
        setHover(part, {}, false, event.position.x);
        setMouseCursor(part == LoopPart::start || part == LoopPart::end ? juce::MouseCursor::LeftRightResizeCursor
                       : part == LoopPart::body ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
        return;
    }
    if (currentTool == Tool::split)
    {
        setHover(LoopPart::none, {}, false, event.position.x);
        setMouseCursor(juce::MouseCursor::IBeamCursor);
        return;
    }
    const auto hit = hitTest(event.position);
    setHover(LoopPart::none, hit.clip != nullptr ? hit.clip->id : juce::Uuid(), hit.zone == Zone::repeat, event.position.x);
    switch (hit.zone)
    {
        case Zone::repeat: setMouseCursor(juce::MouseCursor::CopyingCursor); break;
        case Zone::leftEdge:
        case Zone::rightEdge:
            setMouseCursor(currentTool == Tool::stretch || event.mods.isCommandDown() ? juce::MouseCursor::UpDownLeftRightResizeCursor
                                                                                      : juce::MouseCursor::LeftRightResizeCursor);
            break;
        case Zone::fadeIn:
        case Zone::fadeOut: setMouseCursor(juce::MouseCursor::CrosshairCursor); break;
        case Zone::body: setMouseCursor(juce::MouseCursor::DraggingHandCursor); break;
        case Zone::none: setMouseCursor(juce::MouseCursor::NormalCursor); break;
    }
}

void TimelineComponent::mouseExit(const juce::MouseEvent& event)
{
    setHover(LoopPart::none, {}, false, event.position.x);
}

void TimelineComponent::mouseDown(const juce::MouseEvent& event)
{
    grabKeyboardFocus();
    mouseDownPosition = event.position;
    dragMoved = false;
    drag = Drag::none;
    const auto& state = controller.state();
    const auto at = xToSample(event.position.x);

    if (event.y < rulerHeight)
    {
        if (event.mods.isPopupMenu())
        {
            if (event.y < loopLaneHeight)
                showLoopMenu(at);
            return;
        }
        if (event.y < loopLaneHeight)
        {
            if (controller.engine().isRecording())
                return; // the loop stays as it is while it is recorded into
            const auto part = loopPartAt(event.position);
            drag = part == LoopPart::start ? Drag::loopStart : part == LoopPart::end ? Drag::loopEnd
                 : part == LoopPart::body ? Drag::loopMove : Drag::loopCreate;
            dragAnchorSample = part == LoopPart::body ? at : snap(at, event.mods);
            loopDragStart = state.loopStart;
            loopDragEnd = state.loopEnd;
        }
        else
        {
            drag = Drag::scrub;
            controller.locate(snap(at, event.mods));
        }
        return;
    }

    const auto hit = hitTest(event.position);
    if (hit.track >= 0 && hit.track < static_cast<int>(state.tracks.size()))
        selectTrack(hit.track);

    if (event.mods.isPopupMenu())
    {
        if (hit.clip != nullptr)
        {
            if (! isSelected(hit.clip->id))
                selection = { hit.clip->id };
            repaint();
            showClipMenu(*hit.clip, snap(at, event.mods));
        }
        else
            showLaneMenu(hit.track, snap(at, event.mods));
        return;
    }

    if (hit.clip != nullptr && hit.clip->hasTakes() && takeBadge(clipBounds(*hit.clip, hit.track)).contains(event.position))
    {
        if (! isSelected(hit.clip->id))
            selection = { hit.clip->id };
        showTakeMenu(hit.clip->id);
        return;
    }

    if (hit.clip == nullptr)
    {
        if (! event.mods.isShiftDown())
            selection.clear();
        drag = Drag::marquee;
        marquee = {};
        repaint();
        return;
    }

    if (currentTool == Tool::split)
    {
        const auto id = hit.clip->id;
        const auto position = snap(at, event.mods);
        controller.perform("Teilen", [&](daw::ArrangementState& s) { daw::edit::split(s, id, position); });
        return;
    }

    dragClip = hit.clip->id;
    dragClipStart = hit.clip->start;
    dragAnchorSample = at;
    dragAnchorTrack = hit.track;
    // Pattern clips follow the tempo: their edges always trim.
    const auto stretching = (currentTool == Tool::stretch || event.mods.isCommandDown()) && ! hit.clip->isGenerated();
    switch (hit.zone)
    {
        case Zone::repeat: drag = Drag::repeat; break;
        case Zone::leftEdge: drag = stretching ? Drag::stretchStart : Drag::trimStart; break;
        case Zone::rightEdge: drag = stretching ? Drag::stretchEnd : Drag::trimEnd; break;
        case Zone::fadeIn: drag = Drag::fadeIn; break;
        case Zone::fadeOut: drag = Drag::fadeOut; break;
        default: drag = Drag::move; break;
    }

    if (event.mods.isShiftDown())
    {
        if (isSelected(dragClip)) selection.removeFirstMatchingValue(dragClip);
        else selection.add(dragClip);
    }
    else if (! isSelected(dragClip))
        selection = { dragClip };
    if (drag != Drag::move && drag != Drag::repeat)
        selection = { dragClip };

    origins.clear();
    for (const auto& id : selection)
    {
        int track = -1;
        if (const auto* clip = state.findClip(id, &track))
            origins.push_back({ id, juce::Uuid(), clip->start, track });
    }
    dragCopies = drag == Drag::move && event.mods.isCommandDown();
    // The span of the selection: what a repeat repeats, and what the loop must cover to move along.
    const auto span = selectionRange().value_or(std::make_pair(hit.clip->start, hit.clip->end()));
    repeatFrom = span.second;
    repeatPeriod = span.second - span.first;
    repeatCount = 0;
    loopFollowsClips = drag == Drag::move && ! dragCopies && state.hasLoop()
                    && std::abs(state.loopStart - span.first) <= 2 && std::abs(state.loopEnd - span.second) <= 2;
    loopDragStart = state.loopStart;
    loopDragEnd = state.loopEnd;
    repaint();
}

void TimelineComponent::mouseDrag(const juce::MouseEvent& event)
{
    if (drag == Drag::none)
        return;
    if (! dragMoved && event.position.getDistanceFrom(mouseDownPosition) < 3.0f)
        return;
    const auto at = xToSample(event.position.x);
    const auto& state = controller.state();

    switch (drag)
    {
        case Drag::scrub:
            controller.locate(snap(at, event.mods));
            dragMoved = true;
            return;
        case Drag::loopCreate:
        {
            const auto end = snap(at, event.mods);
            controller.setLoop(true, std::min(dragAnchorSample, end), std::max(dragAnchorSample, end));
            dragMoved = true;
            return;
        }
        case Drag::loopStart:
        case Drag::loopEnd:
        {
            // One edge follows the mouse; past the other one they swap roles.
            const auto edge = snap(std::max<juce::int64>(0, at), event.mods);
            const auto fixed = drag == Drag::loopStart ? loopDragEnd : loopDragStart;
            if (edge != fixed)
                controller.setLoop(state.loopEnabled, std::min(edge, fixed), std::max(edge, fixed));
            dragMoved = true;
            return;
        }
        case Drag::loopMove:
        {
            const auto length = loopDragEnd - loopDragStart;
            const auto start = snap(std::max<juce::int64>(0, loopDragStart + at - dragAnchorSample), event.mods);
            controller.setLoop(state.loopEnabled, start, start + length);
            dragMoved = true;
            return;
        }
        case Drag::marquee:
        {
            dragMoved = true;
            marquee = juce::Rectangle<float>(mouseDownPosition, event.position);
            if (! event.mods.isShiftDown())
                selection.clear();
            for (size_t index = 0; index < state.tracks.size(); ++index)
                for (const auto& clip : state.tracks[index].clips)
                    if (clipBounds(clip, static_cast<int>(index)).intersects(marquee))
                        selection.addIfNotAlreadyThere(clip.id);
            repaint();
            return;
        }
        default: break;
    }

    if (! dragMoved)
    {
        controller.beginGesture();
        dragMoved = true;
        if (dragCopies)
            for (auto& origin : origins)
                origin.copyId = juce::Uuid();
    }

    const auto id = dragClip;
    const auto mods = event.mods;
    switch (drag)
    {
        case Drag::move:
        {
            const auto newStart = snap(dragClipStart + (at - dragAnchorSample), mods);
            auto delta = newStart - dragClipStart;
            auto trackDelta = juce::jlimit(-dragAnchorTrack, static_cast<int>(state.tracks.size()) - 1 - dragAnchorTrack,
                                           trackAt(static_cast<int>(event.position.y)) - dragAnchorTrack);
            for (const auto& origin : origins)
            {
                delta = std::max(delta, -origin.start);
                trackDelta = juce::jlimit(-origin.track, static_cast<int>(state.tracks.size()) - 1 - origin.track, trackDelta);
            }
            const auto copies = dragCopies;
            const auto moves = origins;
            controller.updateGesture([&](daw::ArrangementState& s)
            {
                if (loopFollowsClips)
                {
                    // The loop that lies exactly over these clips is theirs: it moves along.
                    s.loopStart = loopDragStart + delta;
                    s.loopEnd = loopDragEnd + delta;
                }
                if (copies)
                {
                    for (const auto& origin : moves)
                        if (const auto* clip = s.findClip(origin.id))
                        {
                            auto copy = *clip;
                            copy.id = origin.copyId;
                            copy.start = origin.start + delta;
                            daw::edit::place(s, std::move(copy), origin.track + trackDelta);
                        }
                    return;
                }
                std::vector<daw::edit::MoveRequest> requests;
                for (const auto& origin : moves)
                    requests.push_back({ origin.id, origin.start + delta, origin.track + trackDelta });
                daw::edit::moveMany(s, requests);
            });
            if (copies)
            {
                selection.clear();
                for (const auto& origin : moves)
                    selection.add(origin.copyId);
            }
            break;
        }
        case Drag::repeat:
        {
            // A quarter into the next round is enough to add it.
            hoverX = event.position.x;
            repeatCount = repeatPeriod > 0 ? juce::jlimit(0, 63, static_cast<int>(std::floor(static_cast<double>(at - repeatFrom) / static_cast<double>(repeatPeriod) + 0.75))) : 0;
            std::vector<juce::Uuid> ids;
            for (const auto& origin : origins)
                ids.push_back(origin.id);
            controller.updateGesture([&](daw::ArrangementState& s) { daw::edit::repeat(s, ids, repeatCount); });
            repaint();
            break;
        }
        case Drag::trimStart: controller.updateGesture([&](daw::ArrangementState& s) { daw::edit::trimStart(s, id, snap(at, mods)); }); break;
        case Drag::trimEnd: controller.updateGesture([&](daw::ArrangementState& s) { daw::edit::trimEnd(s, id, snap(at, mods)); }); break;
        case Drag::stretchStart: controller.updateGesture([&](daw::ArrangementState& s) { daw::edit::stretchStart(s, id, snap(at, mods)); }); break;
        case Drag::stretchEnd: controller.updateGesture([&](daw::ArrangementState& s) { daw::edit::stretchEnd(s, id, snap(at, mods)); }); break;
        case Drag::fadeIn:
        case Drag::fadeOut:
        {
            const auto fadeIn = drag == Drag::fadeIn;
            controller.updateGesture([&](daw::ArrangementState& s)
            {
                if (const auto* clip = s.findClip(id))
                    daw::edit::setFades(s, id, fadeIn ? at - clip->start : clip->fadeIn, fadeIn ? clip->fadeOut : clip->end() - at);
            });
            break;
        }
        default: break;
    }
}

void TimelineComponent::mouseUp(const juce::MouseEvent& event)
{
    // Coalesced mouse events can skip the last drag position: apply it now.
    if (drag != Drag::none && drag != Drag::marquee && dragMoved)
        mouseDrag(event);
    const auto finished = drag;
    drag = Drag::none;
    if (! dragMoved)
    {
        if (finished == Drag::marquee)
            controller.locate(snap(xToSample(event.position.x), event.mods)); // click on empty space sets the insert marker
        if ((finished == Drag::loopMove || finished == Drag::loopStart || finished == Drag::loopEnd) && event.getNumberOfClicks() < 2)
        {
            // A click on the loop bar switches the loop on or off.
            const auto& state = controller.state();
            if (state.hasLoop())
                controller.setLoop(! state.loopEnabled, state.loopStart, state.loopEnd);
        }
        repaint();
        if (onSelectionChanged) onSelectionChanged();
        return;
    }

    switch (finished)
    {
        case Drag::loopCreate:
        case Drag::loopMove:
        case Drag::loopStart:
        case Drag::loopEnd: cue(LoopCue::ranged); break;
        case Drag::repeat:
            if (repeatCount > 0)
            {
                controller.endGesture(text("Wiederholen"));
                cue(LoopCue::repeated, repeatCount);
            }
            else
                controller.cancelGesture();
            break;
        case Drag::move:
            controller.endGesture(dragCopies ? "Kopieren" : "Verschieben");
            if (loopFollowsClips && controller.state().loopStart != loopDragStart)
                cue(LoopCue::movedWithClips);
            break;
        case Drag::trimStart:
        case Drag::trimEnd: controller.endGesture(text("Clip kürzen")); break;
        case Drag::stretchStart:
        case Drag::stretchEnd: controller.endGesture("Time-Stretch"); break;
        case Drag::fadeIn:
        case Drag::fadeOut: controller.endGesture("Fade"); break;
        default: break;
    }
    marquee = {};
    repaint();
    if (onSelectionChanged) onSelectionChanged();
}

void TimelineComponent::mouseDoubleClick(const juce::MouseEvent& event)
{
    if (event.y < loopLaneHeight && ! controller.engine().isRecording())
    {
        // The loop over the song part below the mouse; without parts over this bar.
        const auto at = xToSample(event.position.x);
        const auto bar = controller.grid().samplesPerBar();
        const auto start = static_cast<juce::int64>(std::llround(std::floor(static_cast<double>(at) / bar + 1.0e-6) * bar));
        const auto part = partRangeAt(at);
        const auto range = part.value_or(std::make_pair(start, start + static_cast<juce::int64>(std::llround(bar))));
        controller.setLoop(true, range.first, range.second);
        cue(LoopCue::part, part ? 1 : 0);
        return;
    }
    if (event.y < rulerHeight)
        return;
    const auto hit = hitTest(event.position);
    if (hit.clip != nullptr && hit.clip->isPattern())
    {
        if (onOpenDrums)
            onOpenDrums(controller.state().tracks[static_cast<size_t>(hit.track)].id, hit.clip->pattern);
    }
    else if (hit.clip != nullptr && hit.clip->isMidi())
    {
        if (onOpenPianoRoll)
            onOpenPianoRoll(hit.clip->id);
    }
    else if (hit.clip == nullptr && hit.track >= 0 && hit.track < static_cast<int>(controller.state().tracks.size())
             && controller.state().tracks[static_cast<size_t>(hit.track)].midi)
    {
        // Double-click on an empty MIDI lane: a new clip from this bar, opened right away.
        const auto bar = controller.grid().samplesPerBar();
        const auto start = static_cast<juce::int64>(std::floor(static_cast<double>(xToSample(event.position.x)) / bar) * bar);
        const auto id = controller.insertMidiClip(controller.state().tracks[static_cast<size_t>(hit.track)].id, start, 4);
        if (! id.isNull() && onOpenPianoRoll)
            onOpenPianoRoll(id);
    }
    else if (hit.clip != nullptr)
        showClipProperties(hit.clip->id);
    else if (hit.track >= static_cast<int>(controller.state().tracks.size()))
        controller.addTrack({}, -1);
}

void TimelineComponent::mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
{
    if (event.mods.isCommandDown())
    {
        // Ctrl + wheel: horizontal zoom around the mouse position.
        const auto amount = wheel.deltaY != 0.0f ? wheel.deltaY : wheel.deltaX;
        zoomBy(std::exp(-amount * 2.5), event.position.x);
    }
    else if (event.mods.isAltDown())
        setTrackHeight(laneHeight + static_cast<int>(std::round(wheel.deltaY * 120.0f)));
    else if (event.mods.isShiftDown() || std::abs(wheel.deltaX) > std::abs(wheel.deltaY))
    {
        const auto amount = std::abs(wheel.deltaX) > std::abs(wheel.deltaY) ? wheel.deltaX : wheel.deltaY;
        setViewStart(firstSample - static_cast<double>(amount) * getWidth() * 0.5 * zoom);
    }
    else
        setScrollY(verticalOffset - static_cast<int>(std::round(wheel.deltaY * 240.0f)));
}

void TimelineComponent::mouseMagnify(const juce::MouseEvent& event, float scaleFactor)
{
    if (scaleFactor > 0.0f)
        zoomBy(1.0 / scaleFactor, event.position.x);
}

void TimelineComponent::fileDragMove(const juce::StringArray&, int x, int y)
{
    dropX = static_cast<float>(x);
    dropTrack = trackAt(y);
    repaint();
}

void TimelineComponent::fileDragExit(const juce::StringArray&)
{
    dropTrack = -2;
    repaint();
}

void TimelineComponent::filesDropped(const juce::StringArray& paths, int x, int y)
{
    dropTrack = -2;
    juce::Array<juce::File> files;
    for (const auto& path : paths)
        if (juce::File(path).existsAsFile())
            files.add(juce::File(path));
    const auto track = trackAt(y);
    controller.importFiles(files, track < 0 ? currentTrack : track, snap(xToSample(static_cast<float>(x)), juce::ModifierKeys::getCurrentModifiers()));
    repaint();
}

//==============================================================================
juce::Rectangle<float> TimelineComponent::takeBadge(juce::Rectangle<float> clipBounds) const
{
    const auto header = clipBounds.withHeight(std::min(16.0f, clipBounds.getHeight()));
    const auto width = std::min(78.0f, std::max(0.0f, header.getWidth() - 8.0f));
    return header.withLeft(header.getRight() - width - 3.0f).withWidth(width).reduced(0.0f, 1.5f);
}

void TimelineComponent::stepTakes(int direction)
{
    std::vector<juce::Uuid> ids;
    for (const auto& id : selection)
        ids.push_back(id);
    controller.stepTakes(ids, direction);
}

void TimelineComponent::showTakeMenu(const juce::Uuid& clipId)
{
    const auto* clip = controller.state().findClip(clipId);
    if (clip == nullptr || ! clip->hasTakes())
        return;
    juce::PopupMenu menu;
    menu.addSectionHeader(text("Takes der Loop-Aufnahme"));
    for (int index = 0; index < static_cast<int>(clip->takes.size()); ++index)
        menu.addItem(text("Take ") + juce::String(index + 1), true, index == clip->activeTake,
                     [this, clipId, index] { controller.selectTake(clipId, index); });
    menu.addSeparator();
    menu.addItem(text("Nächster Take\t]"), [this] { stepTakes(1); });
    menu.addItem(text("Vorheriger Take\t["), [this] { stepTakes(-1); });
    menu.addSeparator();
    menu.addItem(text("Tipp: Clip teilen (Schere), dann pro Teil den besten Take wählen"), false, false, [] {});
    menu.addItem(text("Andere Takes verwerfen"), [this, clipId] { controller.dropOtherTakes(clipId); });
    // Keep the keyboard on the timeline, so [ and ] work right after choosing.
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this).withMousePosition(),
                       [safe = juce::Component::SafePointer<TimelineComponent>(this)](int)
                       {
                           if (safe != nullptr)
                               safe->grabKeyboardFocus();
                       });
}

void TimelineComponent::showClipMenu(const daw::Clip& clip, juce::int64 at)
{
    const auto id = clip.id;
    juce::PopupMenu menu;
    if (clip.isPattern())
    {
        int trackIndex = -1;
        [[maybe_unused]] const auto* found = controller.state().findClip(id, &trackIndex);
        const auto& owner = controller.state().tracks[static_cast<size_t>(std::max(0, trackIndex))];
        juce::PopupMenu patterns;
        for (size_t index = 0; index < owner.patterns.size(); ++index)
            patterns.addItem(owner.patterns[index].name, true, static_cast<int>(index) == clip.pattern, [this, id, index, name = owner.patterns[index].name]
            {
                controller.perform("Pattern wechseln", [&](daw::ArrangementState& s)
                {
                    if (auto* c = s.findClip(id))
                    {
                        c->pattern = static_cast<int>(index);
                        c->name = name;
                    }
                });
            });
        menu.addItem(text("Drumcomputer öffnen"), [this, trackId = owner.id, pattern = clip.pattern] { if (onOpenDrums) onOpenDrums(trackId, pattern); });
        menu.addSubMenu("Pattern wechseln", patterns);
        menu.addSeparator();
    }
    if (clip.isMidi())
    {
        menu.addItem(text("Piano-Roll öffnen"), [this, id] { if (onOpenPianoRoll) onOpenPianoRoll(id); });
        menu.addSeparator();
    }
    if (clip.hasTakes())
    {
        menu.addItem(text("Take wählen … (") + juce::String(clip.activeTake + 1) + "/" + juce::String(static_cast<int>(clip.takes.size())) + ")",
                     [this, id] { showTakeMenu(id); });
        menu.addSeparator();
    }
    menu.addItem(text("Hier teilen"), [this, id, at] { controller.perform("Teilen", [&](daw::ArrangementState& s) { daw::edit::split(s, id, at); }); });
    menu.addItem("Duplizieren\tStrg+D", [this] { duplicateSelection(); });
    menu.addItem("Kopieren\tStrg+C", [this] { copySelection(); });
    menu.addItem("Ausschneiden\tStrg+X", [this] { cutSelection(); });
    menu.addItem(text("Löschen\tEntf"), [this] { deleteSelection(); });
    menu.addSeparator();
    juce::PopupMenu repeats;
    for (const auto times : { 2, 3, 4, 8, 16 })
        repeats.addItem(juce::String(times) + juce::String(juce::CharPointer_UTF8("\xc3\x97")) + text(" hintereinander"), [this, times] { repeatSelection(times - 1); });
    menu.addSubMenu(text("Wiederholen (oder Griff unten rechts ziehen)"), repeats);
    menu.addItem(text("Loop auf Auswahl\tUmschalt+L"), ! controller.engine().isRecording(), false, [this] { loopSelection(); });
    menu.addSeparator();
    menu.addItem("Fades entfernen", [this]
    {
        const auto ids = selection;
        controller.perform("Fades entfernen", [&](daw::ArrangementState& s) { for (const auto& c : ids) daw::edit::setFades(s, c, 0, 0); });
    });
    menu.addSeparator();
    if (! clip.isGenerated())
        menu.addItem(text("Eigenschaften … (Gain, Time-Stretch, Transponieren)"), [this, id] { showClipProperties(id); });
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this).withMousePosition());
}

void TimelineComponent::showLaneMenu(int track, juce::int64 at)
{
    juce::PopupMenu menu;
    menu.addItem(text("Einfügen\tStrg+V"), ! clipboard().empty(), false, [this, at]
    {
        controller.locate(at);
        paste();
    });
    if (track >= 0 && track < static_cast<int>(controller.state().tracks.size()) && controller.state().tracks[static_cast<size_t>(track)].drums)
    {
        const auto& owner = controller.state().tracks[static_cast<size_t>(track)];
        juce::PopupMenu patterns;
        for (size_t index = 0; index < owner.patterns.size(); ++index)
            patterns.addItem(owner.patterns[index].name, [this, trackId = owner.id, index, at]
            {
                controller.insertPatternClip(trackId, static_cast<int>(index), controller.grid().snap(at, 1.0), 4);
            });
        menu.addSubMenu(text("Pattern-Clip einfügen (4 Takte)"), patterns);
        menu.addItem(text("Drumcomputer öffnen"), [this, trackId = owner.id] { if (onOpenDrums) onOpenDrums(trackId, 0); });
        menu.addItem(text("Drum-Arrangement: Editor & Groove-Bibliothek …"), [this, trackId = owner.id, at]
        {
            if (onOpenDrumArrangement)
                onOpenDrumArrangement(trackId, static_cast<int>(std::floor(static_cast<double>(at) / controller.grid().samplesPerBar())));
        });
        menu.addSeparator();
    }
    if (track >= 0 && track < static_cast<int>(controller.state().tracks.size()) && controller.state().tracks[static_cast<size_t>(track)].midi)
    {
        menu.addItem(text("MIDI-Clip einfügen (4 Takte)"), [this, trackId = controller.state().tracks[static_cast<size_t>(track)].id, at]
        {
            const auto bar = controller.grid().samplesPerBar();
            const auto id = controller.insertMidiClip(trackId, static_cast<juce::int64>(std::floor(static_cast<double>(at) / bar) * bar), 4);
            if (! id.isNull() && onOpenPianoRoll)
                onOpenPianoRoll(id);
        });
        menu.addSeparator();
    }
    if (addNewTrackItems)
    {
        // The same list as "+ Spur", so there is one wording and one set of track kinds.
        juce::PopupMenu tracks;
        addNewTrackItems(tracks);
        menu.addSubMenu(text("Neue Spur"), tracks);
    }
    menu.addItem(text("Abspielposition hierher"), [this, at] { controller.locate(at); });
    if (track >= 0 && track < static_cast<int>(controller.state().tracks.size()))
        menu.addItem("Loop auf diesen Takt", ! controller.engine().isRecording(), false, [this, at]
        {
            const auto bar = controller.grid().samplesPerBar();
            const auto start = static_cast<juce::int64>(std::llround(std::floor(static_cast<double>(at) / bar + 1.0e-6) * bar));
            controller.setLoop(true, start, start + static_cast<juce::int64>(std::llround(bar)));
            cue(LoopCue::ranged);
        });
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this).withMousePosition());
}

void TimelineComponent::repeatSelection(int copies)
{
    std::vector<juce::Uuid> ids;
    for (const auto& id : selection)
        ids.push_back(id);
    if (ids.empty() || copies <= 0)
        return;
    controller.perform(text("Wiederholen"), [&](daw::ArrangementState& s) { daw::edit::repeat(s, ids, copies); });
    cue(LoopCue::repeated, copies);
}

void TimelineComponent::showLoopMenu(juce::int64 at)
{
    const auto& state = controller.state();
    const auto grid = controller.grid();
    const auto idle = ! controller.engine().isRecording();
    const auto has = state.hasLoop();
    juce::PopupMenu menu;
    menu.addItem(text("Loop an\tStrg+L"), has && idle, state.loopEnabled, [this]
    {
        const auto& s = controller.state();
        controller.setLoop(! s.loopEnabled, s.loopStart, s.loopEnd);
    });
    menu.addSeparator();
    menu.addItem(selection.isEmpty() ? text("Loop an die Abspielposition\tUmschalt+L") : text("Loop auf die ausgewählten Clips\tUmschalt+L"),
                 idle, false, [this] { loopSelection(); });
    if (! state.chordSections.empty())
    {
        juce::PopupMenu parts;
        for (const auto& part : state.chordSections)
        {
            const auto bar = grid.samplesPerBar();
            const auto start = static_cast<juce::int64>(std::llround(part.firstBar * bar));
            const auto end = static_cast<juce::int64>(std::llround((part.firstBar + part.bars) * bar));
            parts.addItem((part.name.isEmpty() ? text("Teil") : part.name) + text("  ·  Takt ") + juce::String(part.firstBar + 1)
                              + text("–") + juce::String(part.firstBar + part.bars),
                          true, has && state.loopStart == start && state.loopEnd == end, [this, start, end]
            {
                controller.setLoop(true, start, end);
                cue(LoopCue::part, 1);
            });
        }
        menu.addSubMenu(text("Loop auf Songteil (oder Doppelklick)"), parts, idle);
    }
    menu.addItem(text("Loop auf diesen Takt"), idle, false, [this, at]
    {
        const auto bar = controller.grid().samplesPerBar();
        const auto start = static_cast<juce::int64>(std::llround(std::floor(static_cast<double>(at) / bar + 1.0e-6) * bar));
        controller.setLoop(true, start, start + static_cast<juce::int64>(std::llround(bar)));
        cue(LoopCue::ranged);
    });
    menu.addSeparator();
    menu.addItem(text("Eine Loop-Länge weiter\tAlt+→"), has && idle, false, [this] { controller.shiftLoop(1); });
    menu.addItem(text("Eine Loop-Länge zurück\tAlt+←"), has && idle, false, [this] { controller.shiftLoop(-1); });
    menu.addItem(text("Verdoppeln\tAlt+↑"), has && idle, false, [this] { controller.scaleLoop(2.0); });
    menu.addItem(text("Halbieren\tAlt+↓"), has && idle, false, [this] { controller.scaleLoop(0.5); });
    if (const auto counts = controller.loopCounts(); ! counts.empty() && idle)
    {
        // Only audio in the project: the loop may say what the tempo is.
        juce::PopupMenu tempo;
        const auto bars = static_cast<double>(state.loopEnd - state.loopStart) / grid.samplesPerBar();
        for (const auto bar : { 1, 2, 3, 4, 6, 8, 12, 16, 24, 32 })
        {
            const auto bpm = daw::looptempo::tempoFor(state.loopEnd - state.loopStart, state.sampleRate, bar, state.beatsPerBar, state.beatUnit);
            if (bpm >= 40.0 && bpm <= 240.0)
                tempo.addItem(juce::String(bar) + text(bar == 1 ? " Takt  →  " : " Takte  →  ") + juce::String(bpm, 1).replaceCharacter('.', ',') + " BPM",
                              true, std::abs(bars - bar) < 0.002, [this, bar] { controller.fitTempoToLoop(bar); });
        }
        menu.addSeparator();
        menu.addSubMenu(text("Tempo aus dem Loop: Er zählt als"), tempo);
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this).withMousePosition());
}

void TimelineComponent::showClipProperties(const juce::Uuid& id)
{
    const auto* clip = controller.state().findClip(id);
    if (clip == nullptr)
        return;
    auto* window = new juce::AlertWindow("Clip-Eigenschaften", clip->file.getFileName(), juce::MessageBoxIconType::NoIcon, this);
    window->addTextEditor("name", clip->name, "Name");
    window->addTextEditor("gain", juce::String(clip->gainDb, 1), "Gain (dB)");
    window->addTextEditor("stretch", juce::String(clip->stretchRatio * 100.0, 2), text("Time-Stretch (%) – Rubber Band"));
    // The presets that used to be context submenus: picking one fills the field above.
    juce::StringArray stretchPresets { text("Vorgabe wählen …") };
    static constexpr double ratios[] { 0.5, 0.75, 0.9, 1.0, 1.1, 1.25, 1.5, 2.0 };
    for (const auto ratio : ratios)
        stretchPresets.add(percent(ratio));
    stretchPresets.add(text("An ganze Takte anpassen"));
    window->addComboBox("stretchPreset", stretchPresets);
    window->addTextEditor("pitch", juce::String(clip->pitchSemitones, 2), text("Transponieren (Halbtöne)"));
    juce::StringArray pitchPresets { text("Vorgabe wählen …") };
    static constexpr int steps[] { -12, -7, -5, -2, -1, 0, 1, 2, 5, 7, 12 };
    for (const auto step : steps)
        pitchPresets.add((step > 0 ? "+" : "") + juce::String(step) + text(" Halbtöne"));
    window->addComboBox("pitchPreset", pitchPresets);
    if (auto* box = window->getComboBoxComponent("stretchPreset"))
        box->onChange = [window, box, barLength = controller.grid().samplesPerBar(), length = clip->length, current = clip->stretchRatio]
        {
            const auto index = box->getSelectedItemIndex() - 1;
            if (index < 0)
                return;
            auto ratio = index < static_cast<int>(std::size(ratios)) ? ratios[index] : 0.0;
            if (ratio <= 0.0) // whole bars
                ratio = current * std::max(1.0, std::round(static_cast<double>(length) / barLength)) * barLength / static_cast<double>(length);
            if (auto* editor = window->getTextEditor("stretch"))
                editor->setText(juce::String(ratio * 100.0, 2));
        };
    if (auto* box = window->getComboBoxComponent("pitchPreset"))
        box->onChange = [window, box]
        {
            const auto index = box->getSelectedItemIndex() - 1;
            if (index >= 0 && index < static_cast<int>(std::size(steps)))
                if (auto* editor = window->getTextEditor("pitch"))
                    editor->setText(juce::String(steps[index]));
        };
    window->addButton("OK", 1, juce::KeyPress(juce::KeyPress::returnKey));
    window->addButton("Abbrechen", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    window->enterModalState(true, juce::ModalCallbackFunction::create([this, safe = juce::Component::SafePointer<TimelineComponent>(this), window, id](int result)
    {
        if (safe == nullptr || result != 1)
            return;
        const auto name = window->getTextEditorContents("name").trim();
        const auto gain = juce::jlimit(-48.0f, 24.0f, window->getTextEditorContents("gain").getFloatValue());
        const auto ratio = window->getTextEditorContents("stretch").getDoubleValue() / 100.0;
        const auto pitch = window->getTextEditorContents("pitch").getDoubleValue();
        // Stretch and pitch reach every selected clip, as the context submenus did.
        auto targets = selection.contains(id) ? selection : juce::Array<juce::Uuid> { id };
        controller.perform("Clip-Eigenschaften", [&](daw::ArrangementState& s)
        {
            const auto* edited = s.findClip(id);
            const auto stretchChanged = edited != nullptr && ratio > 0.0 && std::abs(edited->stretchRatio - ratio) > 1.0e-6;
            const auto pitchChanged = edited != nullptr && std::abs(edited->pitchSemitones - pitch) > 1.0e-6;
            if (auto* c = s.findClip(id))
            {
                if (name.isNotEmpty())
                    c->name = name;
                c->gainDb = gain;
            }
            for (const auto& target : targets)
            {
                const auto* c = s.findClip(target);
                if (c == nullptr || c->isGenerated())
                    continue;
                if (stretchChanged)
                    daw::edit::setStretchRatio(s, target, ratio);
                if (pitchChanged)
                    daw::edit::setPitch(s, target, pitch);
            }
        });
    }), true);
}
} // namespace nam::ui
