#include "TrackFxComponent.h"

#include <algorithm>

#include "audio/RigChain.h"
#include "ui/rig/ChainBlocks.h"

#include "daw/DawText.h"
#include "ui/components/AmberTheme.h"

namespace nam::ui
{
using Theme = AmberTheme;
using daw::text;

namespace
{
constexpr int firstOwnModelId = 5000, importEntryId = 9001;
}

TrackFxComponent::TrackFxComponent(daw::ArrangementController& c, const juce::Uuid& id, Sources s)
    : controller(c), trackId(id), sources(std::move(s))
{
    insertMode.setButtonText(text("Insert (nachträglich)"));
    printMode.setButtonText("Mit aufnehmen");
    fromLiveRig.setButtonText(text("Live-Rig übernehmen"));
    insertMode.setTooltip(text("Die Spur wird trocken aufgenommen; die Kette läuft bei der Wiedergabe und bleibt jederzeit änderbar."));
    printMode.setTooltip(text("Die Kette wird beim Aufnehmen in die Datei eingerechnet (wie ein Amp vor dem Mikro). Abhören läuft ebenfalls über die Kette."));
    fromLiveRig.setTooltip(text("Kopiert Amp, IR, Pedal, EQs, Effekte und VST3-Zustände vom Live-Rig in diese Spur"));
    for (auto* button : { &insertMode, &printMode })
        button->setRadioGroupId(8123);
    insertMode.setConnectedEdges(juce::Button::ConnectedOnRight);
    printMode.setConnectedEdges(juce::Button::ConnectedOnLeft);

    title.setFont(juce::FontOptions(19.0f, juce::Font::bold));
    title.setColour(juce::Label::textColourId, Theme::text());
    for (auto* label : { &modeInfo })
    {
        label->setColour(juce::Label::textColourId, Theme::subduedText());
        label->setFont(juce::FontOptions(13.0f));
    }

    fillAmps();
    fill(ir, sources.irs, "Kein IR");
    ir.addSeparator();
    ir.addItem(text("IR-Dateien importieren …"), importEntryId);
    configuration.setTextWhenNothingSelected(text("Konfiguration"));
    configuration.setTextWhenNoChoicesAvailable(text("–"));
    fill(pedal, sources.pedals, "Kein NAM-Pedal");

    active.onClick = [this] { enabled = active.getToggleState(); publish(); };
    insertMode.onClick = [this] { print = false; publish(); };
    printMode.onClick = [this] { print = true; publish(); };
    fromLiveRig.onClick = [this]
    {
        if (! sources.captureLiveRig)
            return;
        sound = sources.captureLiveRig();
        // Tracks have no MIDI keyboards.
        auto& links = sound.layout.links;
        links.erase(std::remove_if(links.begin(), links.end(), [](const chain::Link& l) { return l.from == chain::keys; }), links.end());
        enabled = true;
        showState();
        publish();
    };
    // The signal chain, as in the live rig (without MIDI keyboards).
    chainStrip.offerKeyboards = false;
    chainStrip.describe = [this](const chain::Node& node)
    {
        chainblocks::Context context;
        context.ampName = nameOf(sources.amps, sound.namId);
        context.irName = nameOf(sources.irs, sound.irId);
        context.pedalLoaded = sound.namPedalPath.isNotEmpty();
        context.pedalOn = context.pedalLoaded && ! sound.namPedalBypassed;
        context.pedalName = juce::File(sound.namPedalPath).getFileNameWithoutExtension();
        context.rig = trackChain();
        return chainblocks::describe(node, sound, context);
    };
    chainStrip.onToggle = [this](const juce::String& id)
    {
        if (const auto* node = sound.layout.find(id); node != nullptr && ! node->isBuiltin())
        {
            if (auto* rig = trackChain())
                chainblocks::togglePluginBlock(sound, *rig, id);
        }
        else
            if (id == "pedal")
            sound.namPedalBypassed = sound.namPedalPath.isEmpty() || ! sound.namPedalBypassed;
        else
            chainblocks::toggleBuiltin(sound, id);
        enabled = true;
        showState();
        publish();
    };
    chainStrip.onOpen = [this](const juce::String& id) { openBlock(id, true); };
    chainStrip.onLayoutChanged = [this](const chain::Layout& layout)
    {
        sound.layout = layout;
        for (auto it = pluginWindows.begin(); it != pluginWindows.end();) // editors go before their plugins
            it = layout.find(it->first) == nullptr ? pluginWindows.erase(it) : std::next(it);
        enabled = true;
        publish();
        resized();
    };
    chainStrip.plugins = [this] { return sources.plugins ? sources.plugins() : juce::Array<juce::PluginDescription>(); };
    chainStrip.rescanPlugins = [this](std::function<void()> done) { if (sources.rescanPlugins) sources.rescanPlugins(std::move(done)); };
    chainStrip.managePlugins = [this] { if (sources.managePlugins) sources.managePlugins(); };
    chainViewport.setViewedComponent(&chainStrip, false);
    chainViewport.setScrollBarsShown(false, true);
    chainViewport.setScrollBarThickness(8);
    amp.onChange = [this]
    {
        const auto chosen = amp.getSelectedId();
        if (chosen == importEntryId)
        {
            showAmp(); // the entry is an action, not a choice
            return importFiles(true);
        }
        juce::String id;
        if (juce::isPositiveAndBelow(chosen - firstOwnModelId, static_cast<int>(ownModels.size())))
            id = sources.amps[static_cast<size_t>(ownModels[static_cast<size_t>(chosen - firstOwnModelId)])].id;
        else if (juce::isPositiveAndBelow(chosen - 2, ampGroups.size()))
        {
            // An amp of the collection: its first configuration, the others in the box beside it.
            fillConfigurations(ampGroups[chosen - 2]);
            if (! configurationChoices.empty())
                id = sources.amps[static_cast<size_t>(configurationChoices.front())].id;
        }
        sound.namId = id;
        sound.namBypassed = id.isEmpty();
        enabled = true;
        publish();
    };
    configuration.onChange = [this]
    {
        const auto index = configuration.getSelectedId() - 1;
        if (! juce::isPositiveAndBelow(index, static_cast<int>(configurationChoices.size())))
            return;
        sound.namId = sources.amps[static_cast<size_t>(configurationChoices[static_cast<size_t>(index)])].id;
        sound.namBypassed = false;
        enabled = true;
        publish();
    };
    ir.onChange = [this]
    {
        if (ir.getSelectedId() == importEntryId)
        {
            select(ir, sources.irs, sound.irId);
            return importFiles(false);
        }
        const auto index = ir.getSelectedId() - 2;
        sound.irId = juce::isPositiveAndBelow(index, static_cast<int>(sources.irs.size())) ? sources.irs[static_cast<size_t>(index)].id : juce::String();
        sound.irBypassed = sound.irId.isEmpty();
        enabled = true;
        publish();
    };
    pedal.onChange = [this]
    {
        const auto index = pedal.getSelectedItemIndex() - 1;
        sound.namPedalPath = index >= 0 ? sources.pedals[static_cast<size_t>(index)].id : juce::String();
        sound.namPedalBypassed = sound.namPedalPath.isEmpty();
        publish();
    };
    for (auto* box : { &pedal, &amp, &configuration, &ir })
        box->setTooltip(text("Ein- und ausgeschaltet wird am Block in der Signalkette (LED)."));

    const auto setupKnob = [this](RotaryParameterControl& knob, float SoundState::* field)
    {
        knob.setRange(-24.0, 24.0, 0.1);
        knob.setValueFormatter([](double v) { return juce::String(v, 1) + " dB"; });
        knob.onValueChange = [this, field](double value) { sound.*field = static_cast<float>(value); publish(); };
    };
    setupKnob(inputGain, &SoundState::inputGainDb);
    setupKnob(bass, &SoundState::bassDb);
    setupKnob(mid, &SoundState::midDb);
    setupKnob(treble, &SoundState::trebleDb);
    setupKnob(outputGain, &SoundState::outputGainDb);

    pitch.onChange = [this](const PitchShiftComponent::Settings& settings)
    {
        sound.pitchSemitones = settings.semitones;
        sound.pitchMix = settings.mix;
        sound.pitchFormantPreserved = settings.formantPreserved;
        sound.pitchHighQuality = settings.highQuality;
        sound.pitchAnalogOctave = settings.analogOctave;
        publish();
    };
    graphicEq.onChange = [this](bool, const GraphicEqComponent::Bands& bands)
    {
        sound.graphicEqDb = bands;
        publish();
    };
    effects.onStateChanged = [this](const SoundState& edited)
    {
        // The panel owns only the effect rack; everything else stays as set here.
        auto next = edited;
        next.retainAmpFrom(sound);
        // The chain stays; only the compressor position comes from the panel.
        auto layout = sound.layout;
        if (edited.layout.compressorBeforeAmp() != layout.compressorBeforeAmp())
            layout.setCompressorBeforeAmp(edited.layout.compressorBeforeAmp());
        next.layout = layout;
        sound = next;
        publish();
    };

    for (auto* component : std::initializer_list<juce::Component*> { &title, &active, &insertMode, &printMode, &fromLiveRig, &amp, &configuration, &ir, &pedal,
                                                                      &modeInfo, &chainViewport, &inputGain, &bass, &mid, &treble, &outputGain, &effects })
        addAndMakeVisible(*component);
    // As in the rig: the chain selects, its LEDs switch, the panel on the right edits one block.
    effects.setSingleMode(true);
    pitch.setPowerVisible(false);
    pitch.getProperties().set("editorHeight", 236);
    graphicEq.setPowerVisible(false);
    graphicEq.getProperties().set("editorHeight", 340);

    loadFromTrack();
    openBlock("drive", false);
    setSize(1080, 640);
}

TrackFxComponent::~TrackFxComponent()
{
    pluginWindows.clear(); // before the chain could go away
}

void TrackFxComponent::openBlock(const juce::String& id, bool openWindows)
{
    chainStrip.setSelected(id);
    editedBlock = id;
    const std::pair<const char*, int> cards[] { { "drive", 0 }, { "autoWah", 1 }, { "chorus", 2 }, { "delay", 3 },
                                                { "reverb", 4 }, { "compressor", 5 }, { "wah", 6 } };
    for (const auto& [card, index] : cards)
        if (id == card)
            return effects.showCard(index);
    const auto* node = sound.layout.find(id);
    const auto inCard = text("Auswahl und Klangregler stehen links in der Amp-Karte.");
    if (id == "pitch") effects.showCustom(&pitch, "PITCH", ! sound.pitchBypassed);
    else if (id == "geq") effects.showCustom(&graphicEq, "GRAPHIC EQ", ! sound.graphicEqBypassed);
    else if (id == "pedal") effects.showCustom(nullptr, "NAM-PEDAL", sound.namPedalPath.isNotEmpty() && ! sound.namPedalBypassed, inCard);
    else if (id == "amp" || id == "ampEq") effects.showCustom(nullptr, "AMP", ! sound.namBypassed, inCard);
    else if (id == "ir") effects.showCustom(nullptr, "BOX / IR", ! sound.irBypassed, inCard);
    else if (node != nullptr && node->kind == "vst3")
    {
        effects.showCustom(nullptr, "VST3-PLUGIN", ! node->bypassed, text("Das Plugin zeigt seine Einstellungen in einem eigenen Fenster. Ein Klick auf den Block öffnet es wieder."));
        auto* rig = trackChain();
        if (! openWindows || rig == nullptr)
            return;
        if (const auto existing = pluginWindows.find(id); existing != pluginWindows.end())
        {
            existing->second->setVisible(true);
            existing->second->toFront(true);
            return;
        }
        juce::String error;
        if (auto window = chainblocks::openPluginWindow(*rig, id, error))
            pluginWindows[id] = std::move(window);
        else
            modeInfo.setText(error, juce::dontSendNotification);
    }
    else
        effects.showCustom(nullptr, id.toUpperCase(), node == nullptr || ! node->bypassed, text("Rechtsklick auf den Block zeigt seine Einstellungen."));
}

RigChain* TrackFxComponent::trackChain() const
{
    if (const auto* track = controller.state().findTrack(trackId))
        return dynamic_cast<RigChain*>(track->fx->processor.get());
    return nullptr;
}

juce::String TrackFxComponent::nameOf(const std::vector<Choice>& choices, const juce::String& id)
{
    for (const auto& choice : choices)
        if (choice.id == id && id.isNotEmpty())
            return choice.name;
    return {};
}

void TrackFxComponent::fillAmps()
{
    amp.clear(juce::dontSendNotification);
    ampGroups.clear();
    ownModels.clear();
    amp.addItem("Kein NAM-Amp", 1);
    for (size_t index = 0; index < sources.amps.size(); ++index)
    {
        const auto& choice = sources.amps[index];
        if (choice.group.isEmpty())
            ownModels.push_back(static_cast<int>(index));
        else if (! ampGroups.contains(choice.group))
        {
            ampGroups.add(choice.group);
            amp.addItem(choice.group, ampGroups.size() + 1);
        }
    }
    if (! ownModels.empty())
    {
        amp.addSeparator();
        amp.addSectionHeading("Eigene Modelle");
        for (size_t index = 0; index < ownModels.size(); ++index)
            amp.addItem(sources.amps[static_cast<size_t>(ownModels[index])].name, firstOwnModelId + static_cast<int>(index));
    }
    amp.addSeparator();
    amp.addItem(text("NAM-Dateien importieren …"), importEntryId);
}

void TrackFxComponent::fillConfigurations(const juce::String& group)
{
    configuration.clear(juce::dontSendNotification);
    configurationChoices.clear();
    if (group.isNotEmpty())
        for (size_t index = 0; index < sources.amps.size(); ++index)
            if (sources.amps[index].group == group)
            {
                configurationChoices.push_back(static_cast<int>(index));
                configuration.addItem(sources.amps[index].name, static_cast<int>(configurationChoices.size()));
            }
    configuration.setEnabled(! configurationChoices.empty());
}

void TrackFxComponent::showAmp()
{
    amp.setSelectedId(1, juce::dontSendNotification);
    fillConfigurations({});
    for (size_t index = 0; index < sources.amps.size(); ++index)
    {
        const auto& choice = sources.amps[index];
        if (choice.id != sound.namId || sound.namId.isEmpty())
            continue;
        if (choice.group.isEmpty())
        {
            for (size_t own = 0; own < ownModels.size(); ++own)
                if (ownModels[own] == static_cast<int>(index))
                    amp.setSelectedId(firstOwnModelId + static_cast<int>(own), juce::dontSendNotification);
        }
        else
        {
            amp.setSelectedId(ampGroups.indexOf(choice.group) + 2, juce::dontSendNotification);
            fillConfigurations(choice.group);
            for (size_t entry = 0; entry < configurationChoices.size(); ++entry)
                if (configurationChoices[entry] == static_cast<int>(index))
                    configuration.setSelectedId(static_cast<int>(entry) + 1, juce::dontSendNotification);
        }
        break;
    }
}

void TrackFxComponent::importFiles(bool nam)
{
    if (! sources.importFiles)
        return;
    sources.importFiles(nam, [safe = juce::Component::SafePointer<TrackFxComponent>(this)]
    {
        if (safe == nullptr || ! safe->sources.reload)
            return;
        // The lists with what was imported; the callbacks stay.
        auto fresh = safe->sources.reload();
        safe->sources.amps = std::move(fresh.amps);
        safe->sources.irs = std::move(fresh.irs);
        safe->fillAmps();
        fill(safe->ir, safe->sources.irs, "Kein IR");
        safe->ir.addSeparator();
        safe->ir.addItem(text("IR-Dateien importieren …"), importEntryId);
        safe->showState();
    });
}

void TrackFxComponent::fill(juce::ComboBox& box, const std::vector<Choice>& choices, const juce::String& none)
{
    box.clear(juce::dontSendNotification);
    box.addItem(none, 1);
    for (size_t index = 0; index < choices.size(); ++index)
        box.addItem(choices[index].name, static_cast<int>(index) + 2);
}

void TrackFxComponent::select(juce::ComboBox& box, const std::vector<Choice>& choices, const juce::String& id)
{
    box.setSelectedItemIndex(0, juce::dontSendNotification);
    for (size_t index = 0; index < choices.size(); ++index)
        if (choices[index].id == id && id.isNotEmpty())
            box.setSelectedItemIndex(static_cast<int>(index) + 1, juce::dontSendNotification);
}

void TrackFxComponent::loadFromTrack()
{
    const auto* track = controller.state().findTrack(trackId);
    if (track == nullptr)
        return;
    title.setText(text("Spur-Effekte: ") + track->name, juce::dontSendNotification);
    enabled = track->fx->enabled.load();
    print = track->fx->printWhileRecording.load();
    if (const auto stored = SoundState::fromValueTree(track->fx->settings))
        sound = *stored;
    else
    {
        // A new chain starts neutral: no amp, no IR, all effects off.
        sound = SoundState::defaults();
        sound.namBypassed = true;
        sound.irBypassed = true;
    }
    printMode.setEnabled(track->inputChannel >= 0 && ! track->isReturn());
    insertMode.setEnabled(! track->isReturn());
    showState();
}

void TrackFxComponent::showState()
{
    active.setToggleState(enabled, juce::dontSendNotification);
    insertMode.setToggleState(! print, juce::dontSendNotification);
    printMode.setToggleState(print, juce::dontSendNotification);
    showAmp();
    select(ir, sources.irs, sound.irId);
    select(pedal, sources.pedals, sound.namPedalBypassed ? juce::String() : sound.namPedalPath);
    inputGain.setValue(sound.inputGainDb, juce::dontSendNotification);
    bass.setValue(sound.bassDb, juce::dontSendNotification);
    mid.setValue(sound.midDb, juce::dontSendNotification);
    treble.setValue(sound.trebleDb, juce::dontSendNotification);
    outputGain.setValue(sound.outputGainDb, juce::dontSendNotification);
    graphicEq.setValues(sound.graphicEqBypassed, sound.graphicEqDb);
    pitch.setSettings({ sound.pitchBypassed, sound.pitchSemitones, sound.pitchMix, sound.pitchFormantPreserved, sound.pitchHighQuality, sound.pitchAnalogOctave });
    effects.setState(sound);
    {
        const auto* node = sound.layout.find(editedBlock);
        if (editedBlock == "pitch") effects.setCustomOn(! sound.pitchBypassed);
        else if (editedBlock == "geq") effects.setCustomOn(! sound.graphicEqBypassed);
        else if (editedBlock == "pedal") effects.setCustomOn(sound.namPedalPath.isNotEmpty() && ! sound.namPedalBypassed);
        else if (editedBlock == "amp" || editedBlock == "ampEq") effects.setCustomOn(! sound.namBypassed);
        else if (editedBlock == "ir") effects.setCustomOn(! sound.irBypassed);
        else if (node != nullptr && ! node->isBuiltin()) effects.setCustomOn(! node->bypassed);
    }
    const auto stripHeight = chainStrip.preferredHeight();
    chainStrip.setLayout(sound.layout);
    if (chainStrip.preferredHeight() != stripHeight)
        resized(); // links or a side row need the band below the blocks
    const auto* track = controller.state().findTrack(trackId);
    modeInfo.setText(track != nullptr && track->isReturn()
                         ? text("Return-Spur: die Kette bearbeitet, was die Spuren per SEND schicken – Hall/Delay hier auf 100 % Mix lassen.")
                         : track != nullptr && track->printsCarryChain()
                         ? text("Eingefroren: Die Spur spielt die Aufnahme, diese Kette ruht. Auftauen (Schneeflocke im Spurkopf) – dann wirkt jede Änderung hier.")
                         : track != nullptr && track->playsOriginals()
                         ? text("Aufgetaut: Das trockene Original spielt durch diese Kette. Unverändert wieder eingefroren, spielt die Spur wieder die Aufnahme.")
                         : track != nullptr && track->inputChannel < 0 && track->hasOriginals()
                         ? text("Rig-Spur: Die Kette wirkt zusätzlich auf die Aufnahme. Den aufgenommenen Sound selbst ändern: Spur auftauen (Schneeflocke im Spurkopf).")
                         : track != nullptr && track->inputChannel < 0
                         ? text("Rig-Spur: aufgenommen wird das Live-Rig; diese Kette wirkt zusätzlich als Insert bei der Wiedergabe.")
                         : print ? text("Mit aufnehmen: Effekte werden in die Aufnahme eingerechnet.")
                                 : text("Insert: trocken aufnehmen, Effekte bei der Wiedergabe – nachträglich änderbar."),
                     juce::dontSendNotification);
}

void TrackFxComponent::publish()
{
    // Keep what was edited in the plugin windows.
    if (auto* rig = trackChain())
        sound.layout = rig->captureLayout(sound.layout);
    active.setToggleState(enabled, juce::dontSendNotification);
    controller.setTrackFx(trackId, sound.toValueTree(), enabled, print);
    showState();
}

void TrackFxComponent::paint(juce::Graphics& g)
{
    g.fillAll(Theme::surface());
    Theme::drawCard(g, chainCard.toFloat());
    Theme::drawCaption(g, "SIGNALKETTE", chainCard.reduced(16, 0).removeFromTop(34));
    Theme::drawCard(g, ampCard.toFloat());
    Theme::drawCaption(g, text("PEDAL  ·  AMP  ·  KONFIGURATION  ·  BOX"), ampCard.reduced(16, 0).removeFromTop(34));
    Theme::drawCard(g, effects.getBounds().toFloat());
}

void TrackFxComponent::resized()
{
    auto area = getLocalBounds().reduced(14);
    auto top = area.removeFromTop(30);
    title.setBounds(top.removeFromLeft(320));
    fromLiveRig.setBounds(top.removeFromRight(170));
    top.removeFromRight(10);
    printMode.setBounds(top.removeFromRight(160));
    insertMode.setBounds(top.removeFromRight(160));
    top.removeFromRight(10);
    active.setBounds(top);
    area.removeFromTop(4);
    modeInfo.setBounds(area.removeFromTop(20));
    area.removeFromTop(8);

    {
        const auto inner = area.getWidth() - 32;
        const auto stripWidth = chainStrip.preferredWidth(inner);
        const auto stripHeight = chainStrip.preferredHeight() + (stripWidth > inner ? 10 : 0);
        chainCard = area.removeFromTop(34 + stripHeight + 14);
        chainViewport.setBounds(chainCard.reduced(16, 0).withTrimmedTop(34).withHeight(stripHeight));
        chainStrip.setSize(stripWidth, chainStrip.preferredHeight());
    }
    area.removeFromTop(10);

    // Left the amp card, right the editor of the block selected in the chain.
    effects.setBounds(area.removeFromRight(juce::jlimit(380, 440, area.getWidth() * 2 / 5)));
    area.removeFromRight(10);
    ampCard = area;
    auto card = ampCard.reduced(16, 0);
    card.removeFromTop(34);
    auto selectors = card.removeFromTop(30);
    const auto quarter = (selectors.getWidth() - 24) / 4;
    pedal.setBounds(selectors.removeFromLeft(quarter));
    selectors.removeFromLeft(8);
    amp.setBounds(selectors.removeFromLeft(quarter));
    selectors.removeFromLeft(8);
    configuration.setBounds(selectors.removeFromLeft(quarter));
    selectors.removeFromLeft(8);
    ir.setBounds(selectors);
    card.removeFromTop(14);
    card.removeFromBottom(14);
    auto knobs = card.withSizeKeepingCentre(card.getWidth(), juce::jmin(card.getHeight(), 190));
    const auto cell = knobs.getWidth() / 5;
    for (auto* knob : { &inputGain, &bass, &mid, &treble, &outputGain })
        knob->setBounds(knobs.removeFromLeft(cell).reduced(4));
}
} // namespace nam::ui
