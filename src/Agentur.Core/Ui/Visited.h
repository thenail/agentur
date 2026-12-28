#pragma once
#include <algorithm>
#include <optional>
#include <vector>

namespace Agentur::Core::Ui
{
    /// The way the user came, for the back button: as in a browser, but
    /// without a way forward. Place needs Same(other).
    template <class Place>
    class Visited
    {
    public:
        static constexpr size_t Most = 50;

        void Leave(Place const& from, Place const& to)
        {
            if (from.Same(to)) return;
            m_places.push_back(from);
            if (m_places.size() > Most) m_places.erase(m_places.begin());
        }

        /// Takes away what is no longer there, and what would then lead from
        /// a place to itself: the button never does nothing.
        template <class Is>
        void Keep(Is const& is, Place const& now)
        {
            std::erase_if(m_places, [&](Place const& each) { return !is(each); });
            m_places.erase(std::unique(m_places.begin(), m_places.end(), [](Place const& one, Place const& other) { return one.Same(other); }), m_places.end());
            while (!m_places.empty() && m_places.back().Same(now)) m_places.pop_back();
        }

        std::optional<Place> Back()
        {
            if (m_places.empty()) return {};
            auto last = m_places.back();
            m_places.pop_back();
            return last;
        }

        bool Empty() const { return m_places.empty(); }

    private:
        std::vector<Place> m_places;
    };
}
