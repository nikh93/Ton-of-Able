#include "RotaryParameterControl.h"

#include "AmberTheme.h"

namespace nam::ui
{
RotaryParameterControl::RotaryParameterControl(juce::String parameterName)
{
    nameLabel.setText(std::move(parameterName), juce::dontSendNotification);
    nameLabel.setJustificationType(juce::Justification::centred);
    nameLabel.setFont(AmberTheme::captionFont(12.0f));
    nameLabel.setColour(juce::Label::textColourId, AmberTheme::subduedText());
    nameLabel.setMinimumHorizontalScale(0.75f);
    nameLabel.setBorderSize({});
    addAndMakeVisible(nameLabel);

    rotary.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    rotary.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    rotary.setRange(0.0, 1.0);
    rotary.onValueChange = [this]
    {
        updateValueLabel();
        if (onValueChange)
            onValueChange(rotary.getValue());
    };
    addAndMakeVisible(rotary);

    valueLabel.setJustificationType(juce::Justification::centred);
    valueLabel.setFont(AmberTheme::font(13.5f));
    valueLabel.setColour(juce::Label::textColourId, AmberTheme::text());
    valueLabel.setMinimumHorizontalScale(0.8f);
    valueLabel.setBorderSize({});
    // The value belongs to the knob: clicks on either label go to nobody, wheel and drag to the knob.
    nameLabel.setInterceptsMouseClicks(false, false);
    valueLabel.setInterceptsMouseClicks(false, false);
    addAndMakeVisible(valueLabel);
    updateValueLabel();
}

void RotaryParameterControl::setName(juce::String parameterName)
{
    nameLabel.setText(std::move(parameterName), juce::dontSendNotification);
}

void RotaryParameterControl::setRange(const double minimum, const double maximum, const double interval)
{
    rotary.setRange(minimum, maximum, interval);
    updateValueLabel();
}

void RotaryParameterControl::setValue(const double value, const juce::NotificationType notification)
{
    rotary.setValue(value, notification);
    if (notification == juce::dontSendNotification)
        updateValueLabel();
}

double RotaryParameterControl::getValue() const noexcept { return rotary.getValue(); }

void RotaryParameterControl::setValueFormatter(std::function<juce::String(double)> formatter)
{
    valueFormatter = std::move(formatter);
    updateValueLabel();
}

void RotaryParameterControl::resized()
{
    // Name, knob and value form one stack, centred in a tall cell.
    constexpr int nameHeight = 17, valueHeight = 18, largestKnob = 124;
    const auto knob = juce::jmin(getWidth(), getHeight() - nameHeight - valueHeight, largestKnob);
    auto area = getLocalBounds().withSizeKeepingCentre(getWidth(), juce::jmin(getHeight(), juce::jmax(40, knob) + nameHeight + valueHeight));
    nameLabel.setBounds(area.removeFromTop(nameHeight));
    valueLabel.setBounds(area.removeFromBottom(valueHeight));
    rotary.setBounds(area);
}

void RotaryParameterControl::updateValueLabel()
{
    const auto value = rotary.getValue();
    valueLabel.setText(valueFormatter ? valueFormatter(value) : juce::String(value, 2), juce::dontSendNotification);
}
} // namespace nam::ui
