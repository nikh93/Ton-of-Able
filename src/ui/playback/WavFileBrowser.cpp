#include "WavFileBrowser.h"

#include "../components/AmberTheme.h"

#include <algorithm>

namespace nam::ui
{
WavFileBrowser::WavFileBrowser()
{
    list.setRowHeight(28);
    list.setColour(juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    addAndMakeVisible(list);
}

void WavFileBrowser::setDirectory(const juce::File& directory)
{
    currentDirectory = directory;
    refresh();
}

void WavFileBrowser::refresh()
{
    wavFiles.clear();
    if (currentDirectory.isDirectory())
        currentDirectory.findChildFiles(wavFiles, juce::File::findFiles, false, "*.wav");
    std::sort(wavFiles.begin(), wavFiles.end(), [](const juce::File& a, const juce::File& b)
    {
        return a.getFileName().compareNatural(b.getFileName()) < 0;
    });
    list.updateContent();
    repaint();
}

int WavFileBrowser::getNumRows() { return wavFiles.size(); }

void WavFileBrowser::paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (!juce::isPositiveAndBelow(row, wavFiles.size())) return;
    const auto box = juce::Rectangle<float>(0.0f, 1.0f, static_cast<float>(width), static_cast<float>(height - 2)).reduced(2.0f, 0.0f);
    if (selected)
    {
        g.setColour(AmberTheme::amber().withAlpha(0.18f));
        AmberTheme::fillRounded(g, box, 6.0f);
        g.setColour(AmberTheme::amber());
        AmberTheme::fillRounded(g, juce::Rectangle<float>(box.getX() + 1.0f, box.getY() + 6.0f, 3.0f, box.getHeight() - 12.0f), 1.5f);
    }
    g.setColour(selected ? AmberTheme::amberBright() : AmberTheme::text());
    g.setFont(AmberTheme::font(13.5f));
    g.drawText(wavFiles.getReference(row).getFileNameWithoutExtension(), box.reduced(12.0f, 0.0f), juce::Justification::centredLeft, true);
}

void WavFileBrowser::selectedRowsChanged(int row)
{
    if (juce::isPositiveAndBelow(row, wavFiles.size()) && onFileSelected)
        onFileSelected(wavFiles.getReference(row));
}

void WavFileBrowser::listBoxItemDoubleClicked(int row, const juce::MouseEvent&)
{
    if (juce::isPositiveAndBelow(row, wavFiles.size()) && onFileSelected)
        onFileSelected(wavFiles.getReference(row));
}

void WavFileBrowser::paint(juce::Graphics& g)
{
    AmberTheme::drawWell(g, getLocalBounds().toFloat(), 8.0f);
    if (wavFiles.isEmpty())
    {
        g.setColour(AmberTheme::subduedText());
        g.setFont(AmberTheme::font(13.0f));
        g.drawFittedText(currentDirectory.isDirectory() ? juce::String("Keine WAV-Dateien in diesem Ordner")
                                                        : juce::String(juce::CharPointer_UTF8("\xe2\x80\x9eOrdner\xe2\x80\x9c w\xc3\xa4hlt einen Ordner mit WAV-Dateien, \xe2\x80\x9e" "Datei\xe2\x80\x9c \xc3\xb6" "ffnet eine einzelne.")),
                         getLocalBounds().reduced(14), juce::Justification::centred, 2);
    }
}

void WavFileBrowser::resized() { list.setBounds(getLocalBounds().reduced(4)); }
}
