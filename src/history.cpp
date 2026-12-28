#include "history.h"

void History::add(const QString &key, double t, double v)
{
    auto &d = m_data[key];
    if (!d.isEmpty() && d.last().y() == v && t - d.last().x() < 1)
        return;
    d.append({t, v});
    // Briši u komadima da se lista ne pomiče pri svakom očitanju.
    if (d.size() % 256 == 0) {
        qsizetype n = 0;
        while (n < d.size() && d[n].x() < t - MaxSeconds)
            ++n;
        d.remove(0, n);
    }
}

void History::clear()
{
    m_data.clear();
    emit cleared();
}
