#include "UpdatePage.h"

#include "ui/components/AmberTheme.h"

namespace nam::ui
{
namespace
{
using Theme = AmberTheme;
using update::Updater;

juce::String text(const char* utf8) { return juce::String(juce::CharPointer_UTF8(utf8)); }
} // namespace

UpdatePage::UpdatePage(Updater& u, std::function<void()> quit) : updater(u), quitApp(std::move(quit))
{
    versions.setFont(Theme::font(16.0f, true));
    versions.setColour(juce::Label::textColourId, Theme::text());
    status.setFont(Theme::font(13.5f));
    status.setColour(juce::Label::textColourId, Theme::text());
    status.setMinimumHorizontalScale(0.8f);
    help.setFont(Theme::font(12.5f));
    help.setColour(juce::Label::textColourId, Theme::subduedText());
    help.setJustificationType(juce::Justification::topLeft);
    for (auto* label : { &versions, &status, &help })
        addAndMakeVisible(*label);

    checkButton.setButtonText(text("Nach Updates suchen"));
    checkButton.setTooltip(text("Fragt bei GitHub nach einer neueren Version von JamFoundry"));
    checkButton.onClick = [this] { updater.check(); };
    installButton.setColour(juce::TextButton::buttonColourId, Theme::amber());
    installButton.setColour(juce::TextButton::textColourOffId, Theme::onText());
    installButton.onClick = [this]
    {
        if (updater.state() == Updater::State::downloading)
            updater.cancel();
        else
            updater.install(quitApp);
    };
    pageButton.setButtonText(text("Release-Seite öffnen"));
    pageButton.setTooltip(text("Zeigt die Versionen und Downloads auf GitHub im Browser"));
    pageButton.onClick = [this] { juce::URL(updater.releasePage()).launchInDefaultBrowser(); };
    for (auto* button : { &checkButton, &installButton, &pageButton })
        addAndMakeVisible(*button);

    progressBar.setColour(juce::ProgressBar::foregroundColourId, Theme::amber());
    progressBar.setColour(juce::ProgressBar::backgroundColourId, Theme::well());
    progressBar.setPercentageDisplay(false);
    addChildComponent(progressBar);

    changes.setMultiLine(true, true);
    changes.setReadOnly(true);
    changes.setScrollbarsShown(true);
    changes.setCaretVisible(false);
    changes.setFont(Theme::font(13.5f));
    changes.setColour(juce::TextEditor::backgroundColourId, Theme::well());
    changes.setColour(juce::TextEditor::textColourId, Theme::text());
    changes.setColour(juce::TextEditor::outlineColourId, Theme::outline());
    changes.setColour(juce::TextEditor::focusedOutlineColourId, Theme::outline());
    changes.setIndents(10, 8);
    addAndMakeVisible(changes);

    updater.addChangeListener(this);
    refresh();
}

UpdatePage::~UpdatePage() { updater.removeChangeListener(this); }

void UpdatePage::visibilityChanged()
{
    // Asks GitHub only when the page is opened, never in the background.
    if (isShowing() && ! checkedOnce && updater.state() == Updater::State::idle)
    {
        checkedOnce = true;
        updater.check();
    }
}

void UpdatePage::changeListenerCallback(juce::ChangeBroadcaster*) { refresh(); }

void UpdatePage::refresh()
{
    using State = Updater::State;
    const auto state = updater.state();
    const auto& newer = updater.newerReleases();
    const auto* asset = updater.updateAsset();
    const auto installed = updater.currentVersion().toString();
    const bool busy = state == State::checking || state == State::downloading || state == State::installing;

    auto line = "Installiert: JamFoundry " + installed;
    if (! newer.empty())
        line << text("   →   Neu: ") << newer.front().version.toString();
    versions.setText(line, juce::dontSendNotification);

    status.setText(updater.message().isNotEmpty() ? updater.message() : text("Noch nicht gesucht."), juce::dontSendNotification);
    status.setColour(juce::Label::textColourId, state == State::failed ? Theme::danger()
                                                : state == State::available ? Theme::amberBright()
                                                : state == State::upToDate ? Theme::positive() : Theme::text());

    juce::String helpText;
    if (state == State::idle || state == State::checking)
        helpText = text("JamFoundry fragt nur hier, wenn du diese Seite öffnest oder suchst, bei GitHub nach neuen Versionen.");
    else if (updater.installKind() == update::InstallKind::unmanaged)
        helpText = text("Diese Installation kann sich nicht selbst aktualisieren (kein Schreibrecht auf den Programmordner, "
                        "eine Systeminstallation oder ein Entwickler-Build). Die neue Version gibt es auf der Release-Seite.");
    else if (! newer.empty() && asset == nullptr)
        helpText = text("Für diese Art der Installation enthält das Release keine passende Datei. Die neue Version gibt es auf der Release-Seite.");
    else
    {
        helpText = text("„Update starten“ lädt die neue Version herunter, beendet JamFoundry, spielt sie ein und startet neu. "
                        "Einstellungen, Projekte, Modelle, Presets und Plugins bleiben erhalten; das offene Projekt wird wie beim "
                        "normalen Beenden gespeichert.");
        if (updater.installKind() == update::InstallKind::windowsInstaller)
            helpText << text(" Windows fragt dabei eventuell nach Administratorrechten.");
    }
    help.setText(helpText, juce::dontSendNotification);

    checkButton.setEnabled(! busy);
    const bool canInstall = (state == State::available || state == State::failed) && asset != nullptr;
    installButton.setVisible(canInstall || state == State::downloading || state == State::installing);
    installButton.setEnabled(canInstall || state == State::downloading);
    const auto size = asset != nullptr ? text(" (") + juce::String(juce::roundToInt(static_cast<double>(asset->size) / (1024.0 * 1024.0))) + " MB)" : juce::String();
    installButton.setButtonText(state == State::downloading ? text("Abbrechen")
                                : state == State::failed ? text("Erneut versuchen") + size
                                                         : text("Update starten") + size);
    progress = updater.progress();
    progressBar.setVisible(state == State::downloading || state == State::installing);
    if (state == State::installing)
        progress = -1.0;

    if (newer.empty())
    {
        changesCaption = text("ÄNDERUNGEN");
        shownLog = {};
        changes.setFont(Theme::font(13.5f));
        changes.setColour(juce::TextEditor::textColourId, Theme::subduedText());
        changes.setText(state == State::upToDate ? text("Keine neuen Änderungen – du hast die neueste Version.") : juce::String(), false);
    }
    else
    {
        changesCaption = text("ÄNDERUNGEN SEIT ") + installed;
        const auto log = update::changeLog(newer);
        if (shownLog != log)
        {
            shownLog = log;
            // Each release's heading line in amber, its notes in the normal text colour.
            changes.clear();
            for (const auto& block : juce::StringArray::fromTokens(log, "\n", ""))
            {
                const bool heading = block.startsWith("JamFoundry ");
                changes.setFont(Theme::font(heading ? 14.5f : 13.5f, heading));
                changes.setColour(juce::TextEditor::textColourId, heading ? Theme::amberBright() : Theme::text());
                changes.insertTextAtCaret(block + "\n");
            }
            changes.moveCaretToTop(false);
        }
    }
    resized();
    repaint();
}

void UpdatePage::paint(juce::Graphics& g)
{
    Theme::drawCard(g, versionCard.toFloat());
    Theme::drawCaption(g, "VERSION", versionCard.reduced(16, 0).removeFromTop(36));
    Theme::drawCard(g, changesCard.toFloat());
    Theme::drawCaption(g, changesCaption, changesCard.reduced(16, 0).removeFromTop(36));
}

void UpdatePage::resized()
{
    auto area = getLocalBounds().reduced(14);
    versionCard = area.removeFromTop(184);
    area.removeFromTop(12);
    changesCard = area;

    auto card = versionCard.reduced(16, 0).withTrimmedTop(36);
    versions.setBounds(card.removeFromTop(26));
    status.setBounds(card.removeFromTop(24));
    card.removeFromTop(4);
    auto row = card.removeFromTop(30);
    checkButton.setBounds(row.removeFromLeft(170));
    row.removeFromLeft(8);
    if (installButton.isVisible())
    {
        installButton.setBounds(row.removeFromLeft(200));
        row.removeFromLeft(8);
    }
    pageButton.setBounds(row.removeFromRight(170));
    row.removeFromRight(8);
    progressBar.setBounds(row.withSizeKeepingCentre(row.getWidth(), 10));
    card.removeFromTop(10);
    help.setBounds(card.removeFromTop(44));

    changes.setBounds(changesCard.reduced(16, 0).withTrimmedTop(36).withTrimmedBottom(16));
}
} // namespace nam::ui
