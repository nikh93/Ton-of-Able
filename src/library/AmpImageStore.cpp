#include "AmpImageStore.h"

AmpImageStore::AmpImageStore(juce::File folder) : root(std::move(folder)) {}

juce::String AmpImageStore::keyForAmp(const juce::String& ampId)
{
    return "amp/" + ampId;
}

juce::String AmpImageStore::keyForModelFile(const juce::File& namFile)
{
    return "model/" + namFile.getFileNameWithoutExtension().toLowerCase();
}

juce::String AmpImageStore::fileStem(const juce::String& key)
{
    // Readable, legal on every file system, and unique even when two keys differ only in odd characters.
    const auto readable = key.retainCharacters("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_ ")
                             .replaceCharacter(' ', '-').substring(0, 60);
    return readable + "-" + juce::String::toHexString(key.hashCode64()).paddedLeft('0', 16);
}

void AmpImageStore::load()
{
    records.clear();
    const auto document = juce::JSON::parse(indexFile().loadFileAsString());
    const auto* entries = document.getProperty("images", {}).getArray();
    if (entries == nullptr)
        return;
    for (const auto& entry : *entries)
    {
        const auto key = entry.getProperty("key", {}).toString();
        if (key.isEmpty())
            continue;
        AmpImageRecord record;
        record.state = entry.getProperty("state", {}).toString() == "found" ? AmpImageRecord::State::found : AmpImageRecord::State::notFound;
        record.file = entry.getProperty("file", {}).toString();
        record.title = entry.getProperty("title", {}).toString();
        record.creator = entry.getProperty("creator", {}).toString();
        record.pageUrl = entry.getProperty("page", {}).toString();
        record.fromUser = static_cast<bool>(entry.getProperty("fromUser", false));
        record.checked = static_cast<juce::int64>(entry.getProperty("checked", 0));
        records[key] = std::move(record);
    }
}

bool AmpImageStore::save() const
{
    juce::Array<juce::var> entries;
    for (const auto& [key, record] : records)
    {
        auto* object = new juce::DynamicObject();
        object->setProperty("key", key);
        object->setProperty("state", record.state == AmpImageRecord::State::found ? "found" : "notFound");
        if (record.state == AmpImageRecord::State::found)
        {
            object->setProperty("file", record.file);
            object->setProperty("title", record.title);
            object->setProperty("creator", record.creator);
            object->setProperty("page", record.pageUrl);
            if (record.fromUser)
                object->setProperty("fromUser", true);
        }
        object->setProperty("checked", record.checked);
        entries.add(juce::var(object));
    }
    auto* document = new juce::DynamicObject();
    document->setProperty("version", 1);
    document->setProperty("images", entries);
    if (! root.createDirectory())
        return false;
    return indexFile().replaceWithText(juce::JSON::toString(juce::var(document)));
}

const AmpImageRecord* AmpImageStore::find(const juce::String& key) const
{
    const auto found = records.find(key);
    if (found == records.end())
        return nullptr;
    // A picture deleted by hand counts as never looked up: it is fetched again.
    if (found->second.state == AmpImageRecord::State::found && ! root.getChildFile(found->second.file).existsAsFile())
        return nullptr;
    return &found->second;
}

juce::File AmpImageStore::imageFile(const juce::String& key) const
{
    const auto* record = find(key);
    return record != nullptr && record->state == AmpImageRecord::State::found ? root.getChildFile(record->file) : juce::File();
}

bool AmpImageStore::setFound(const juce::String& key, const juce::MemoryBlock& imageData, const juce::String& extension, AmpImageRecord details)
{
    if (key.isEmpty() || imageData.isEmpty() || ! root.createDirectory())
        return false;
    const auto previous = records.find(key);
    const auto oldFile = previous != records.end() ? previous->second.file : juce::String();
    details.state = AmpImageRecord::State::found;
    details.file = fileStem(key) + "." + extension.toLowerCase();
    details.checked = juce::Time::currentTimeMillis();
    if (! root.getChildFile(details.file).replaceWithData(imageData.getData(), imageData.getSize()))
        return false;
    if (oldFile.isNotEmpty() && oldFile != details.file)
        root.getChildFile(oldFile).deleteFile();
    records[key] = std::move(details);
    return save();
}

void AmpImageStore::setNotFound(const juce::String& key)
{
    if (key.isEmpty())
        return;
    if (const auto previous = records.find(key); previous != records.end() && previous->second.file.isNotEmpty())
        root.getChildFile(previous->second.file).deleteFile();
    AmpImageRecord record;
    record.state = AmpImageRecord::State::notFound;
    record.checked = juce::Time::currentTimeMillis();
    records[key] = std::move(record);
    save();
}

void AmpImageStore::remove(const juce::String& key)
{
    const auto found = records.find(key);
    if (found == records.end())
        return;
    if (found->second.file.isNotEmpty())
        root.getChildFile(found->second.file).deleteFile();
    records.erase(found);
    save();
}

int AmpImageStore::forgetNotFound()
{
    const auto removed = static_cast<int>(std::erase_if(records, [](const auto& entry) { return entry.second.state == AmpImageRecord::State::notFound; }));
    if (removed > 0)
        save();
    return removed;
}

int AmpImageStore::count(AmpImageRecord::State state) const
{
    int total = 0;
    for (const auto& [key, record] : records)
        if (record.state == state && find(key) != nullptr)
            ++total;
    return total;
}
