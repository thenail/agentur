#include "pch.h"
#include "Lines.h"

namespace Agentur::Core
{
    void TrimEnd(std::wstring& text)
    {
        while (!text.empty() && (text.back() == L' ' || text.back() == L'\t' || text.back() == L'\r' || text.back() == L'\n')) text.pop_back();
    }

    namespace
    {
        void Emit(std::string_view text, std::function<void(std::string_view)> const& line)
        {
            if (!text.empty() && text.back() == '\r') text.remove_suffix(1);
            if (!text.empty()) line(text);
        }
    }

    void LineSplitter::Feed(std::string_view bytes, std::function<void(std::string_view)> const& line)
    {
        while (!bytes.empty())
        {
            auto end = bytes.find('\n');
            auto part = bytes.substr(0, end);

            if (!m_skipping && m_rest.size() + part.size() > m_limit)
            {
                m_skipping = true;
                ++m_dropped;
                m_rest.clear();
                m_rest.shrink_to_fit();
            }

            if (end == std::string_view::npos)
            {
                if (!m_skipping) m_rest.append(part);
                return;
            }

            if (m_skipping)
                m_skipping = false;
            else if (m_rest.empty())
                Emit(part, line);
            else
            {
                m_rest.append(part);
                // Taken first: a handler may feed this splitter again.
                auto whole = std::exchange(m_rest, {});
                Emit(whole, line);
            }
            bytes.remove_prefix(end + 1);
        }
    }

    void LineSplitter::Finish(std::function<void(std::string_view)> const& line)
    {
        m_skipping = false;
        auto whole = std::exchange(m_rest, {});
        Emit(whole, line);
    }
}
