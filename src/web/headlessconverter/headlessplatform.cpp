/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2026 MuseScore Limited and others
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
#include "headlessplatform.h"

#include <emscripten/eventloop.h>

#include <QCoreApplication>
#include <QtGui/private/qfreetypefontdatabase_p.h>
#include <qpa/qplatformscreen.h>
#include <qpa/qwindowsysteminterface.h>

using namespace mu::headlessconverter;

// ============================================================================
// HeadlessEventDispatcher
// ============================================================================

HeadlessEventDispatcher::~HeadlessEventDispatcher()
{
    if (m_nativeTimerId) {
        emscripten_clear_timeout(m_nativeTimerId);
    }
    m_timerInfo.clearTimers();
}

bool HeadlessEventDispatcher::processEvents(QEventLoop::ProcessEventsFlags flags)
{
    emit awake();

    QCoreApplication::sendPostedEvents();

    bool activated = false;
    if (!(flags & QEventLoop::X11ExcludeTimers)) {
        activated = m_timerInfo.activateTimers() > 0;
        updateNativeTimer();
    }

    return activated;
}

void HeadlessEventDispatcher::registerSocketNotifier(QSocketNotifier*)
{
    qWarning("HeadlessEventDispatcher: socket notifiers are not supported");
}

void HeadlessEventDispatcher::unregisterSocketNotifier(QSocketNotifier*)
{
}

void HeadlessEventDispatcher::registerTimer(Qt::TimerId timerId, Duration interval, Qt::TimerType timerType, QObject* object)
{
    m_timerInfo.registerTimer(timerId, interval, timerType, object);
    updateNativeTimer();
}

bool HeadlessEventDispatcher::unregisterTimer(Qt::TimerId timerId)
{
    bool ok = m_timerInfo.unregisterTimer(timerId);
    updateNativeTimer();
    return ok;
}

bool HeadlessEventDispatcher::unregisterTimers(QObject* object)
{
    bool ok = m_timerInfo.unregisterTimers(object);
    updateNativeTimer();
    return ok;
}

QList<QAbstractEventDispatcher::TimerInfoV2> HeadlessEventDispatcher::timersForObject(QObject* object) const
{
    return m_timerInfo.registeredTimers(object);
}

QAbstractEventDispatcher::Duration HeadlessEventDispatcher::remainingTime(Qt::TimerId timerId) const
{
    return m_timerInfo.remainingDuration(timerId);
}

void HeadlessEventDispatcher::wakeUp()
{
    if (!m_wakeUpPending) {
        m_wakeUpPending = true;
        emscripten_set_timeout(&HeadlessEventDispatcher::onWakeUp, 0, this);
    }
}

void HeadlessEventDispatcher::interrupt()
{
    // processEvents() never blocks, so there is nothing to interrupt
}

void HeadlessEventDispatcher::onWakeUp(void* self)
{
    auto d = static_cast<HeadlessEventDispatcher*>(self);
    d->m_wakeUpPending = false;
    d->processEvents(QEventLoop::AllEvents);
}

void HeadlessEventDispatcher::onNativeTimeout(void* self)
{
    auto d = static_cast<HeadlessEventDispatcher*>(self);
    d->m_nativeTimerId = 0;
    d->processEvents(QEventLoop::AllEvents);
}

void HeadlessEventDispatcher::updateNativeTimer()
{
    if (m_nativeTimerId) {
        emscripten_clear_timeout(m_nativeTimerId);
        m_nativeTimerId = 0;
    }

    std::optional<Duration> wait = m_timerInfo.timerWait();
    if (wait) {
        double ms = std::chrono::duration<double, std::milli>(*wait).count();
        m_nativeTimerId = emscripten_set_timeout(&HeadlessEventDispatcher::onNativeTimeout, ms, this);
    }
}

// ============================================================================
// HeadlessIntegration
// ============================================================================

namespace {
class HeadlessScreen : public QPlatformScreen
{
public:
    QRect geometry() const override { return QRect(0, 0, 1920, 1080); }
    int depth() const override { return 32; }
    QImage::Format format() const override { return QImage::Format_ARGB32_Premultiplied; }
    QDpi logicalDpi() const override { return QDpi(96, 96); }
    QDpi logicalBaseDpi() const override { return QDpi(96, 96); }
};
}

HeadlessIntegration::HeadlessIntegration()
    : m_fontDatabase(std::make_unique<QFreeTypeFontDatabase>()), m_screen(new HeadlessScreen())
{
    QWindowSystemInterface::handleScreenAdded(m_screen);
}

HeadlessIntegration::~HeadlessIntegration()
{
    QWindowSystemInterface::handleScreenRemoved(m_screen);
}

bool HeadlessIntegration::hasCapability(Capability cap) const
{
    switch (cap) {
    case ThreadedPixmaps:
    case OpenGL:
    case ThreadedOpenGL:
    case MultipleWindows:
        return false;
    default:
        return QPlatformIntegration::hasCapability(cap);
    }
}

QPlatformFontDatabase* HeadlessIntegration::fontDatabase() const
{
    return m_fontDatabase.get();
}

QPlatformWindow* HeadlessIntegration::createPlatformWindow(QWindow*) const
{
    qFatal("HeadlessIntegration: windows are not supported");
    return nullptr;
}

QPlatformBackingStore* HeadlessIntegration::createPlatformBackingStore(QWindow*) const
{
    qFatal("HeadlessIntegration: windows are not supported");
    return nullptr;
}

QAbstractEventDispatcher* HeadlessIntegration::createEventDispatcher() const
{
    return new HeadlessEventDispatcher();
}

QPlatformIntegration* HeadlessIntegrationPlugin::create(const QString& key, const QStringList&)
{
    if (key.compare(QLatin1String("headless"), Qt::CaseInsensitive) == 0) {
        return new HeadlessIntegration();
    }
    return nullptr;
}
