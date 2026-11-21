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
#pragma once

#include <memory>

#include <QAbstractEventDispatcher>
#include <QtCore/private/qtimerinfo_unix_p.h>
#include <QtCore/private/qwasmsuspendresumecontrol_p.h>
#include <qpa/qplatformintegration.h>
#include <qpa/qplatformintegrationplugin.h>

class QPlatformScreen;

namespace mu::headlessconverter {
//! Event dispatcher for HeadlessIntegration. Qt's QEventDispatcherWasm schedules its
//! timers via `window.setTimeout`, which doesn't exist in Web Workers and Node.js;
//! this one uses the Emscripten event loop API, which works in all of them.
//! Posted events and timers are processed from the JS event loop.
class HeadlessEventDispatcher : public QAbstractEventDispatcherV2
{
public:
    ~HeadlessEventDispatcher() override;

    bool processEvents(QEventLoop::ProcessEventsFlags flags) override;

    void registerSocketNotifier(QSocketNotifier* notifier) override;
    void unregisterSocketNotifier(QSocketNotifier* notifier) override;

    void registerTimer(Qt::TimerId timerId, Duration interval, Qt::TimerType timerType, QObject* object) override;
    bool unregisterTimer(Qt::TimerId timerId) override;
    bool unregisterTimers(QObject* object) override;
    QList<TimerInfoV2> timersForObject(QObject* object) const override;
    Duration remainingTime(Qt::TimerId timerId) const override;

    void wakeUp() override;
    void interrupt() override;

private:
    static void onNativeTimeout(void* self);
    static void onWakeUp(void* self);
    void updateNativeTimer();

    QTimerInfoList m_timerInfo;
    long m_nativeTimerId = 0;
    bool m_wakeUpPending = false;
};

//! A Qt platform integration without windows, for running QtGui (fonts, QPainter
//! on QImage/QPaintDevice) where the "wasm" platform can't be used: it needs a
//! browser DOM, so it doesn't work in Web Workers or Node.js.
//! Fonts come from Qt's FreeType font database, populated by addApplicationFont().
//! Like Qt's wasm platform, it provides the QWasmSuspendResumeControl through which
//! QtCore receives JS callbacks, e.g. the results of the navigator.permissions queries
//! QCoreApplication makes at startup in browsers (Node.js has no navigator.permissions).
class HeadlessIntegration : public QPlatformIntegration
{
public:
    HeadlessIntegration();
    ~HeadlessIntegration() override;

    bool hasCapability(Capability cap) const override;
    QPlatformFontDatabase* fontDatabase() const override;

    QPlatformWindow* createPlatformWindow(QWindow* window) const override;
    QPlatformBackingStore* createPlatformBackingStore(QWindow* window) const override;
    QAbstractEventDispatcher* createEventDispatcher() const override;

private:
    QWasmSuspendResumeControl m_suspendResumeControl;
    std::unique_ptr<QPlatformFontDatabase> m_fontDatabase;
    QPlatformScreen* m_screen = nullptr;
};

class HeadlessIntegrationPlugin : public QPlatformIntegrationPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QPlatformIntegrationFactoryInterface_iid FILE "headlessplatform.json")
public:
    QPlatformIntegration* create(const QString& key, const QStringList& params) override;
};
}
