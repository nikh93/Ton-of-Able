#pragma once

#include <map>

#include <juce_core/juce_core.h>

/** What is known about the picture of one amp. */
struct AmpImageRecord
{
    enum class State { found, notFound };

    State state = State::notFound;
    juce::String file;      // image file inside the store's folder (found only)
    juce::String title;     // the tone's title on TONE3000
    juce::String creator;   // user name of the tone's creator
    juce::String pageUrl;   // the tone's page
    bool fromUser = false;  // chosen by hand: never replaced by a search
    juce::int64 checked = 0; // milliseconds since the epoch
};

/** Pictures of amps, kept in the app's data folder together with an index.

    The index also remembers amps for which no picture was found, so they are
    not searched again on every start (forgetNotFound() clears that memory).
    Message thread only: it reads and writes files. */
class AmpImageStore final
{
public:
    explicit AmpImageStore(juce::File folder);

    [[nodiscard]] const juce::File& folder() const noexcept { return root; }

    /** Key of a bundled amp (all its configurations share one picture). */
    [[nodiscard]] static juce::String keyForAmp(const juce::String& ampId);
    /** Key of a model that is only known by its file. */
    [[nodiscard]] static juce::String keyForModelFile(const juce::File& namFile);

    void load();
    bool save() const;

    /** The record, or null if the amp was never looked up (or its picture file is gone). */
    [[nodiscard]] const AmpImageRecord* find(const juce::String& key) const;
    /** The stored picture, or a non-existent file. */
    [[nodiscard]] juce::File imageFile(const juce::String& key) const;

    /** Stores the encoded picture (extension without dot, e.g. "jpg") and saves the index. */
    bool setFound(const juce::String& key, const juce::MemoryBlock& imageData, const juce::String& extension, AmpImageRecord details);
    void setNotFound(const juce::String& key);
    /** Forgets an amp completely, picture included. */
    void remove(const juce::String& key);
    /** Forgets every "not found", so these amps are searched again. Returns how many. */
    int forgetNotFound();

    [[nodiscard]] int count(AmpImageRecord::State) const;

private:
    [[nodiscard]] juce::File indexFile() const { return root.getChildFile("index.json"); }
    [[nodiscard]] static juce::String fileStem(const juce::String& key);

    juce::File root;
    std::map<juce::String, AmpImageRecord> records;
};
