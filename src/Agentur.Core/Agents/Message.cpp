#include "pch.h"
#include "Agents/Message.h"
#include "Lines.h"
#include "Chat/Words.h"

namespace Agentur::Core::Agents
{
    using Json::TextOf;
    using Json::Value;

    namespace
    {
        /// More than this no agent takes.
        constexpr long long MostBytes = 20 * 1024 * 1024;
        constexpr std::wstring_view LinkBegins = L"[Resource link: file:///";

        std::string BytesOf(std::wstring const& path)
        {
            std::string bytes;
            HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) return bytes;
            LARGE_INTEGER size{};
            if (GetFileSizeEx(file, &size) && size.QuadPart <= MostBytes)
            {
                bytes.resize(static_cast<size_t>(size.QuadPart));
                DWORD read = 0;
                if (!ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr)) read = 0;
                bytes.resize(read);
            }
            CloseHandle(file);
            return bytes;
        }

        std::wstring FromUri(std::wstring_view rest)
        {
            std::string bytes;
            auto narrow = Json::ToUtf8(rest);
            for (size_t i = 0; i < narrow.size(); ++i)
            {
                if (narrow[i] == '%' && i + 2 < narrow.size() && isxdigit(static_cast<unsigned char>(narrow[i + 1])) && isxdigit(static_cast<unsigned char>(narrow[i + 2])))
                {
                    bytes.push_back(static_cast<char>(std::stoi(narrow.substr(i + 1, 2), nullptr, 16)));
                    i += 2;
                }
                else bytes.push_back(narrow[i] == '/' ? '\\' : narrow[i]);
            }
            return Json::FromUtf8(bytes);
        }

        bool IsFull(std::wstring_view path) { return path.size() > 3 && ((iswalpha(path[0]) && path[1] == L':' && path[2] == L'\\') || path.starts_with(L"\\\\")); }
    }

    bool Attached::Load()
    {
        auto bytes = Picture ? BytesOf(Path) : std::string();
        Media = PictureKind(bytes);
        Data = Media.empty() ? std::wstring() : Base64(bytes);
        return Picture = !Media.empty();
    }

    Value Message::ToJson(std::vector<Attached> const& files)
    {
        auto list = Value::MakeArray();
        for (auto const& file : files)
        {
            auto each = Value::MakeObject();
            each.Set(L"name", file.Name);
            each.Set(L"path", file.Path);
            if (file.Picture) each.Set(L"picture", true);
            list.Append(each);
        }
        return list;
    }

    std::vector<Attached> Message::FilesIn(Value const* files)
    {
        std::vector<Attached> list;
        if (files)
            for (auto const& each : files->Items())
                if (auto path = TextOf(each, L"path"); !path.empty())
                {
                    auto name = TextOf(each, L"name");
                    list.push_back({ name.empty() ? Chat::FileName(path) : name, path, Json::IsSet(each, L"picture") });
                }
        return list;
    }

    Value Message::ToJson() const
    {
        auto value = Value::MakeObject();
        if (!Id.empty()) value.Set(L"id", Id);
        value.Set(L"text", Text);
        if (!Files.empty()) value.Set(L"files", ToJson(Files));
        return value;
    }

    Message Message::FromJson(Value const& value)
    {
        Message message(TextOf(value, L"text"));
        message.Id = TextOf(value, L"id");
        message.Files = FilesIn(value.Find(L"files"));
        return message;
    }

    Message Together(std::vector<Message> messages)
    {
        if (messages.empty()) return {};
        auto all = std::move(messages.front());
        for (size_t i = 1; i < messages.size(); ++i)
        {
            auto& next = messages[i];
            if (!next.Text.empty()) all.Text += (all.Text.empty() ? L"" : L"\n\n") + next.Text;
            for (auto& file : next.Files) all.Files.push_back(std::move(file));
        }
        return all;
    }

    std::wstring WithFiles(Message const& message)
    {
        std::wstring files;
        for (auto const& file : message.Files)
            if (!file.Picture) files += (files.empty() ? L"" : L"\n") + (L"@\"" + file.Path + L"\"");
        return message.Text + (message.Text.empty() || files.empty() ? L"" : L"\n\n") + files;
    }

    std::vector<Attached> TakeFiles(std::wstring& text)
    {
        std::vector<Attached> files;
        for (;;)
        {
            auto end = text.find_last_not_of(L" \t\r\n");
            if (end == std::wstring::npos) break;
            auto from = text.find_last_of(L'\n', end);
            from = from == std::wstring::npos ? 0 : from + 1;
            auto line = std::wstring_view(text).substr(from, end + 1 - from);
            std::wstring path;
            if (line.starts_with(L"@\"") && line.ends_with(L"\"") && line.size() > 3) path = line.substr(2, line.size() - 3);
            else if (line.starts_with(LinkBegins) && line.ends_with(L"]")) path = FromUri(line.substr(LinkBegins.size(), line.size() - LinkBegins.size() - 1));
            if (!IsFull(path) || path.find(L'"') != std::wstring::npos) break;
            files.insert(files.begin(), Attached{ Chat::FileName(path), path });
            text.resize(from);
        }
        if (!files.empty()) TrimEnd(text);
        return files;
    }

    std::wstring FileUri(std::wstring_view path)
    {
        std::wstring uri = L"file:///";
        constexpr wchar_t hex[] = L"0123456789ABCDEF";
        for (auto c : Json::ToUtf8(path))
        {
            auto byte = static_cast<unsigned char>(c);
            if (c == '\\') uri += L'/';
            else if (isalnum(byte) || strchr("/:-_.~", c)) uri += static_cast<wchar_t>(byte);
            else uri += { L'%', hex[byte >> 4], hex[byte & 15] };
        }
        return uri;
    }

    std::wstring Base64(std::string_view bytes)
    {
        constexpr wchar_t letters[] = L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::wstring text;
        text.reserve((bytes.size() + 2) / 3 * 4);
        for (size_t i = 0; i < bytes.size(); i += 3)
        {
            unsigned three = 0;
            for (size_t k = 0; k < 3; ++k) three = three << 8 | (i + k < bytes.size() ? static_cast<unsigned char>(bytes[i + k]) : 0);
            text += letters[three >> 18];
            text += letters[three >> 12 & 63];
            text += i + 1 < bytes.size() ? letters[three >> 6 & 63] : L'=';
            text += i + 2 < bytes.size() ? letters[three & 63] : L'=';
        }
        return text;
    }

    std::wstring PictureKind(std::string_view bytes)
    {
        if (bytes.starts_with("\x89PNG\r\n\x1a\n")) return L"image/png";
        if (bytes.starts_with("\xFF\xD8\xFF")) return L"image/jpeg";
        if (bytes.starts_with("GIF8")) return L"image/gif";
        if (bytes.size() > 12 && bytes.starts_with("RIFF") && bytes.substr(8, 4) == "WEBP") return L"image/webp";
        return {};
    }
}
