/*****************************************************************************
 * Copyright (C) 2021 the VideoLAN team
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#include "color_scheme_model.hpp"

#include "qt.hpp"

#include <QEvent>
#include <QGuiApplication>
#include <QPalette>
#include <QStyleHints>

#if defined(Q_OS_LINUX) && defined(QT_DBUS_LIB)
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingReply>

namespace {
const QString portalService = QStringLiteral("org.freedesktop.portal.Desktop");
const QString portalPath = QStringLiteral("/org/freedesktop/portal/desktop");
const QString portalSettings = QStringLiteral("org.freedesktop.portal.Settings");
const QString appearance = QStringLiteral("org.freedesktop.appearance");
const QString colorScheme = QStringLiteral("color-scheme");
}
#endif

ColorSchemeModel::ColorSchemeModel(QObject* parent)
    : QAbstractListModel(parent)
    , m_list {{qtr("System"), ColorScheme::System}, {qtr("Day"), ColorScheme::Day}, {qtr("Night"), ColorScheme::Night}}
    , m_currentIndex {0}
{
    connect(this, &ColorSchemeModel::currentChanged, this, &ColorSchemeModel::effectiveSchemeChanged);
    connect(qGuiApp->styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
        if (currentScheme() == System)
            emit effectiveSchemeChanged();
    });
    qGuiApp->installEventFilter(this);
#if defined(Q_OS_LINUX) && defined(QT_DBUS_LIB)
    // Portable builds may lack the desktop's Qt platform theme plugin.
    QDBusConnection::sessionBus().connect(portalService, portalPath, portalSettings,
        QStringLiteral("SettingChanged"), {appearance, colorScheme}, QString(),
        this, SLOT(readPortalScheme()));
    readPortalScheme();
#endif
}

bool ColorSchemeModel::eventFilter(QObject *object, QEvent *event)
{
    if (event->type() == QEvent::ApplicationPaletteChange && object == qGuiApp && currentScheme() == System)
        emit effectiveSchemeChanged();
    return QAbstractListModel::eventFilter(object, event);
}

void ColorSchemeModel::readPortalScheme()
{
#if defined(Q_OS_LINUX) && defined(QT_DBUS_LIB)
    auto message = QDBusMessage::createMethodCall(portalService, portalPath, portalSettings,
                                                 QStringLiteral("Read"));
    message << appearance << colorScheme;
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(message), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        const QDBusPendingReply<QDBusVariant> reply = *watcher;
        watcher->deleteLater();
        if (reply.isError())
            return;
        // Settings.Read can wrap the value in a second variant.
        QVariant value = reply.value().variant();
        if (value.metaType() == QMetaType::fromType<QDBusVariant>())
            value = value.value<QDBusVariant>().variant();
        const auto preference = value.toUInt();
        const auto scheme = preference == 1 ? Night : preference == 2 ? Day : System;
        if (m_portalScheme == scheme)
            return;
        m_portalScheme = scheme;
        if (currentScheme() == System)
            emit effectiveSchemeChanged();
    });
#endif
}

ColorSchemeModel::ColorScheme ColorSchemeModel::systemPreference() const
{
    if (m_portalScheme != System)
        return m_portalScheme;
    switch (qGuiApp->styleHints()->colorScheme())
    {
    case Qt::ColorScheme::Dark: return Night;
    case Qt::ColorScheme::Light: return Day;
    default: return System;
    }
}

bool ColorSchemeModel::isLight() const
{
    const auto scheme = currentScheme() == System ? systemPreference() : currentScheme();
    if (scheme != System)
        return scheme == Day;
    const auto palette = qGuiApp->palette();
    return palette.color(QPalette::Base).lightness() >= palette.color(QPalette::Text).lightness();
}

int ColorSchemeModel::rowCount(const QModelIndex &) const
{
    return m_list.count();
}

Qt::ItemFlags ColorSchemeModel::flags (const QModelIndex &index) const
{
    Qt::ItemFlags defaultFlags = QAbstractListModel::flags(index);
    if (index.isValid())
        return defaultFlags | Qt::ItemIsUserCheckable;
    return defaultFlags;
}

QVariant ColorSchemeModel::data(const QModelIndex &index, const int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid))
        return QVariant {};

    if (role == Qt::CheckStateRole)
        return m_currentIndex == index.row() ? Qt::Checked : Qt::Unchecked;

    if (role == Qt::DisplayRole)
        return m_list[index.row()].text;

    return QVariant {};
}

bool ColorSchemeModel::setData(const QModelIndex &index,
                               const QVariant &value, const int role)
{
    if (role == Qt::CheckStateRole
            && checkIndex(index, CheckIndexOption::IndexIsValid)
            && index.row() != m_currentIndex
            && value.typeId() == QMetaType::Bool
            && value.toBool())
    {
        setCurrentIndex(index.row());
        return true;
    }

    return false;
}

int ColorSchemeModel::currentIndex() const
{
    return m_currentIndex;
}

void ColorSchemeModel::setCurrentIndex(const int newIndex)
{
    if (m_currentIndex == newIndex)
        return;

    const auto oldIndex = this->index(m_currentIndex);
    m_currentIndex = newIndex;
    if (m_currentIndex < 0 || m_currentIndex >= m_list.size())
        m_currentIndex = 0;

    emit dataChanged(index(m_currentIndex), index(m_currentIndex), {Qt::CheckStateRole});
    emit dataChanged(oldIndex, oldIndex, {Qt::CheckStateRole});
    emit currentChanged();
}

QString ColorSchemeModel::currentText() const
{
    return m_list[m_currentIndex].text;
}

QVector<ColorSchemeModel::Item> ColorSchemeModel::getSchemes() const
{
    return m_list;
}

ColorSchemeModel::ColorScheme ColorSchemeModel::currentScheme() const
{
    return m_list[m_currentIndex].scheme;
}

void ColorSchemeModel::indexChanged(const int i)
{
    emit dataChanged(index(i), index(i));
    if (i == m_currentIndex)
        emit currentChanged();
}
