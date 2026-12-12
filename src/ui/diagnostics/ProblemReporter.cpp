#include "ProblemReporter.h"

namespace nam::ui
{
namespace
{
juce::String text(const char* utf8)
{
    return juce::String(juce::CharPointer_UTF8(utf8));
}

/** What only the system's own tools tell: power plan and graphics driver.
    Background thread; each tool gets a few seconds. */
juce::String machineDetails()
{
    juce::String details;
#if JUCE_WINDOWS
    const auto run = [&details](const juce::String& title, const juce::String& command)
    {
        juce::ChildProcess process;
        if (! process.start(command, juce::ChildProcess::wantStdOut))
            return;
        // Reads until the tool closes its output; a tool that hangs is given up on.
        juce::String output;
        const auto deadline = juce::Time::getMillisecondCounter() + 8000;
        char buffer[512];
        for (;;)
        {
            const auto read = process.readProcessOutput(buffer, sizeof(buffer));
            if (read > 0)
                output += juce::String::fromUTF8(buffer, read);
            else if (! process.isRunning())
                break;
            if (juce::Time::getMillisecondCounter() > deadline)
            {
                process.kill();
                break;
            }
        }
        if (output.trim().isNotEmpty())
            details << title << ":\n" << output.trim() << "\n\n";
    };
    run("Energiesparplan", "powercfg /getactivescheme");
    run("Grafik", "powershell -NoProfile -NonInteractive -Command \"Get-CimInstance Win32_VideoController | Format-List Name,DriverVersion,DriverDate\"");
#endif
    return details;
}

juce::String megabytes(juce::int64 bytes)
{
    return juce::String(static_cast<double>(bytes) / (1024.0 * 1024.0), 1).replaceCharacter('.', ',') + " MB";
}
}

ProblemReporter::ProblemReporter(AudioEngine& audioEngine, Sources newSources, juce::Component* dialogParent)
    : engine(audioEngine), sources(std::move(newSources)), parent(dialogParent)
{
    // Captures left behind by a crash.
    for (const auto& file : juce::File::getSpecialLocation(juce::File::tempDirectory).findChildFiles(juce::File::findFiles, false, "JamFoundry-Problem-*.wav"))
        if (juce::Time::getCurrentTime() - file.getLastModificationTime() > juce::RelativeTime::hours(1.0))
            file.deleteFile();
}

ProblemReporter::~ProblemReporter()
{
    stopTimer();
    prompt.reset();
    if (isCapturing())
        engine.flightRecorder().stopCapture().wav.deleteFile();
    if (pending != nullptr)
        pending->capture.wav.deleteFile();
    if (worker.joinable())
        worker.join();
}

bool ProblemReporter::isCapturing() const noexcept
{
    return engine.flightRecorder().isCapturing();
}

double ProblemReporter::capturedSeconds() const noexcept
{
    return engine.flightRecorder().capturedSeconds();
}

void ProblemReporter::startCapture()
{
    if (isCapturing() || isBusy())
        return;
    const auto wav = juce::File::getSpecialLocation(juce::File::tempDirectory)
                         .getNonexistentChildFile("JamFoundry-Problem-" + juce::String(juce::Time::currentTimeMillis()), ".wav", false);
    if (const auto started = engine.flightRecorder().startCapture(wav); started.failed())
    {
        statusText = started.getErrorMessage();
        return;
    }
    engine.diagnosticLog().log(Logger::Level::info, "[Report] capture started");
    statusText = text("Aufnahme läuft. Führe das Problem vor und beende dann die Aufnahme.");
    startTimer(200);
}

void ProblemReporter::timerCallback()
{
    if (! isCapturing())
        stopTimer();
    else if (engine.flightRecorder().captureEnded())
        finishCapture();
}

void ProblemReporter::mark()
{
    engine.flightRecorder().addMarker();
    engine.diagnosticLog().log(Logger::Level::info, "[Report] marker set at " + juce::String(capturedSeconds(), 1) + " s");
}

void ProblemReporter::finishCapture()
{
    if (! isCapturing())
        return;
    stopTimer();
    auto capture = engine.flightRecorder().stopCapture();
    engine.diagnosticLog().log(Logger::Level::info, "[Report] capture ended: " + juce::String(capture.sampleRate > 0.0 ? static_cast<double>(capture.audioSamples) / capture.sampleRate : 0.0, 1) + " s");
    if (capture.isEmpty())
    {
        capture.wav.deleteFile();
        statusText = text("Es wurde nichts aufgenommen: Das Audiogerät läuft nicht.");
        return;
    }
    statusText = "Aufnahme beendet.";
    ask(gather(std::move(capture), "Aufnahme eines Soundproblems"), "Soundproblem melden", text("Was war zu hören, und wann?"));
}

void ProblemReporter::reportLast()
{
    if (isCapturing() || isBusy())
        return;
    auto capture = engine.flightRecorder().takeLast();
    if (capture.isEmpty())
    {
        statusText = text("Es gibt noch nichts zu melden: Das Audiogerät läuft nicht.");
        return;
    }
    ask(gather(std::move(capture), text("Rückblick: die letzten Sekunden vor der Meldung")), "Die letzten 30 Sekunden melden", text("Was war zu hören, und wann?"));
}

void ProblemReporter::exportLog()
{
    if (isCapturing() || isBusy())
        return;
    ask(gather({}, "Protokoll ohne Tonaufnahme"), "Protokoll exportieren", text("Worum geht es?"));
}

problemreport::Input ProblemReporter::gather(FlightRecorder::Capture capture, const juce::String& kind) const
{
    problemreport::Input input;
    input.kind = kind;
    // The computer from a little before the capture on (without one: the last minute).
    const auto from = capture.isEmpty() ? SystemProbe::now() - 60000000000ull : capture.blocks.front().startNs;
    const auto lead = 3000000000ull;
    input.system = engine.systemProbe().samplesSince(from > lead ? from - lead : 0);
    input.processes = engine.systemProbe().busiestProcesses(from, 12, input.processSpanSeconds);
    input.capture = std::move(capture);
    if (sources.trackNames != nullptr)
        input.trackNames = sources.trackNames();
    if (sources.state != nullptr)
        input.state = sources.state();
    input.logFile = engine.diagnosticLog().file();
    return input;
}

void ProblemReporter::ask(problemreport::Input input, const juce::String& title, const juce::String& question)
{
    pending = std::make_unique<problemreport::Input>(std::move(input));
    const auto withAudio = ! pending->capture.isEmpty();
    prompt = std::make_unique<juce::AlertWindow>(title,
        question + text("\n\nDer Bericht wird als eine ZIP-Datei gespeichert, die du per E-Mail oder WhatsApp schicken kannst. Er enthält ")
            + (withAudio ? text("die Tonaufnahme (was zu hören war und das trockene Eingangssignal), die Messwerte jedes Audioblocks, ") : juce::String())
            + text("die Auslastung des Rechners und die Programme, die dabei am meisten gerechnet haben, den Zustand von JamFoundry und das Protokoll. "
                   "Verschickt wird nichts automatisch."),
        juce::MessageBoxIconType::QuestionIcon, parent);
    prompt->addTextEditor("note", {}, {});
    prompt->addButton("Bericht speichern", 1, juce::KeyPress(juce::KeyPress::returnKey));
    prompt->addButton("Verwerfen", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    prompt->enterModalState(true, juce::ModalCallbackFunction::create([self = juce::WeakReference<ProblemReporter>(this)](int result)
    {
        if (self == nullptr || self->prompt == nullptr || self->pending == nullptr)
            return;
        auto input = std::move(*self->pending);
        input.note = self->prompt->getTextEditorContents("note").trim();
        self->prompt->setVisible(false);
        self->pending.reset();
        // The window is inside its own callback: it goes once the callback is over.
        juce::MessageManager::callAsync([self] { if (self != nullptr && self->pending == nullptr) self->prompt.reset(); });
        if (result == 1)
            self->build(std::move(input));
        else
        {
            input.capture.wav.deleteFile();
            self->statusText = "Bericht verworfen.";
        }
    }), false);
}

void ProblemReporter::build(problemreport::Input input)
{
    if (worker.joinable())
        worker.join();
    writing = true;
    statusText = text("Bericht wird geschrieben …");
    engine.diagnosticLog().log(Logger::Level::info, "[Report] writing report (" + input.kind + ")");
    const auto zip = problemreport::defaultTarget();
    worker = std::thread([self = juce::WeakReference<ProblemReporter>(this), input = std::move(input), zip]() mutable
    {
        input.state << "\n" << machineDetails();
        const auto result = problemreport::write(input, zip);
        juce::MessageManager::callAsync([self, result, zip]
        {
            if (self != nullptr)
                self->finished(result, zip);
        });
    });
}

void ProblemReporter::finished(const juce::Result& result, const juce::File& zip)
{
    writing = false;
    if (result.failed())
    {
        statusText = result.getErrorMessage();
        engine.diagnosticLog().log(Logger::Level::error, "[Report] " + result.getErrorMessage());
        return;
    }
    const auto size = zip.getSize();
    engine.diagnosticLog().log(Logger::Level::info, "[Report] written: " + zip.getFullPathName() + " (" + juce::String(size) + " bytes)");
    statusText = "Bericht gespeichert (" + megabytes(size) + "): " + zip.getFileName();
    zip.revealToUser();
    // Mail providers stop at 20 to 25 MB.
    const auto large = size > 19 * 1024 * 1024;
    juce::AlertWindow::showAsync(juce::MessageBoxOptions()
                                     .withIconType(juce::MessageBoxIconType::InfoIcon)
                                     .withTitle("Bericht gespeichert")
                                     .withMessage(zip.getFullPathName() + " (" + megabytes(size) + ")\n\n"
                                                  + (large ? text("Für die meisten E-Mail-Postfächer ist die Datei zu groß. Schick sie als Dokument über WhatsApp oder über einen Link (Cloud-Speicher).")
                                                           : text("Schick die Datei so, wie sie ist, als Anhang per E-Mail oder als Dokument über WhatsApp.")))
                                     .withButton("OK")
                                     .withAssociatedComponent(parent),
                                 nullptr);
}
} // namespace nam::ui
