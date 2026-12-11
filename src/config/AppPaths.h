#pragma once

#include <juce_data_structures/juce_data_structures.h>

/** Folder names of the app and the type of its project files. */
namespace apppaths
{
inline const juce::String appName { "JamFoundry" };

/** The app's folder inside `parent` (settings and log in AppData, see AppSettings). */
inline juce::File folderIn(const juce::File& parent)
{
    return parent.getChildFile(appName);
}

/** Documents/JamFoundry: the model folder and new projects. */
inline juce::File documentsFolder()
{
    return folderIn(juce::File::getSpecialLocation(juce::File::userDocumentsDirectory));
}

inline const juce::Identifier projectType { "JamFoundryProject" };

inline bool isProject(const juce::ValueTree& tree)
{
    return tree.hasType(projectType);
}
} // namespace apppaths
