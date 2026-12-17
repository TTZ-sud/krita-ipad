/*
 *  SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "referenceboard_plugin.h"
#include "referenceboard_dock.h"

#include <kpluginfactory.h>
#include <KoDockFactoryBase.h>
#include <KoDockRegistry.h>

K_PLUGIN_FACTORY_WITH_JSON(ReferenceBoardPluginFactory, "krita_referenceboarddocker.json", registerPlugin<ReferenceBoardPlugin>();)

class ReferenceBoardDockFactory : public KoDockFactoryBase
{
public:
    ReferenceBoardDockFactory() = default;

    QString id() const override
    {
        return QStringLiteral("ReferenceBoardDocker");
    }

    QDockWidget *createDockWidget() override
    {
        ReferenceBoardDock *dockWidget = new ReferenceBoardDock();
        dockWidget->setObjectName(id());
        return dockWidget;
    }

    DockPosition defaultDockPosition() const override
    {
        return DockRight;
    }
};

ReferenceBoardPlugin::ReferenceBoardPlugin(QObject *parent, const QVariantList &)
    : QObject(parent)
{
    KoDockRegistry::instance()->add(new ReferenceBoardDockFactory());
}

ReferenceBoardPlugin::~ReferenceBoardPlugin() = default;

#include "referenceboard_plugin.moc"
