#pragma once

#include <juce_core/juce_core.h>

struct CuratedAmpModel
{
    juce::String ampId;
    juce::String ampName;
    juce::String manufacturer;
    juce::String configurationId;
    juce::String configurationName;
    juce::String captureType;
    juce::String category;
    juce::String gainLevel;
    juce::String namFile;
    juce::String recommendedIrFile;
    juce::String description;
    juce::String metadataJson;
    juce::String sourceUrl; // where the capture comes from, e.g. its page on TONE3000
    juce::StringArray tags;
};

class CuratedAmpLibrary final
{
public:
    bool load(const juce::File& catalogFile, juce::String* error = nullptr, bool append = false);
    const juce::Array<CuratedAmpModel>& models() const noexcept { return entries; }
    const CuratedAmpModel* find(const juce::String& ampId, const juce::String& configurationId) const noexcept;
    const CuratedAmpModel* findByFile(const juce::String& fileName) const noexcept;
    /** A TONE3000 page that shows this amp: the catalog's "ampImages" entry, else
        the page one of the amp's captures comes from. Empty if none is known. */
    juce::String imagePage(const juce::String& ampId) const;

private:
    juce::Array<CuratedAmpModel> entries;
    juce::StringPairArray imagePages; // ampId -> page
};
