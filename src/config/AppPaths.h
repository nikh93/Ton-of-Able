#pragma once

#include <juce_data_structures/juce_data_structures.h>

/** Folder names of the app. It was called "Ton of Able" up to v0.3.0; a folder
    created under that name stays in use, so the settings, models and projects
    of an existing installation are found without moving any files. */
namespace apppaths
{
inline const juce::String appName { "JamFoundry" };
inline const juce::String legacyAppName { "Ton of Able" };

/** The app's folder name inside `parent`: the old name only while that folder
    exists and no folder with the new name does. */
inline juce::String folderNameIn(const juce::File& parent, const juce::String& current = appName,
                                 const juce::String& legacy = legacyAppName)
{
    return ! parent.getChildFile(current).exists() && parent.getChildFile(legacy).isDirectory() ? legacy : current;
}

inline juce::File folderIn(const juce::File& parent, const juce::String& current = appName,
                           const juce::String& legacy = legacyAppName)
{
    return parent.getChildFile(folderNameIn(parent, current, legacy));
}

/** Documents/JamFoundry: the model folder and new projects. */
inline juce::File documentsFolder()
{
    return folderIn(juce::File::getSpecialLocation(juce::File::userDocumentsDirectory));
}

/** Project files written before the rename carry the old root type. */
inline const juce::Identifier projectType { "JamFoundryProject" };
inline const juce::Identifier legacyProjectType { "TonOfAbleProject" };

inline bool isProject(const juce::ValueTree& tree)
{
    return tree.hasType(projectType) || tree.hasType(legacyProjectType);
}
} // namespace apppaths
