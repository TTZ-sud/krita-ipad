/*
 *  SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef REFERENCEBOARD_PLUGIN_H
#define REFERENCEBOARD_PLUGIN_H

#include <QObject>
#include <QVariantList>

class ReferenceBoardPlugin : public QObject
{
    Q_OBJECT
public:
    ReferenceBoardPlugin(QObject *parent, const QVariantList &);
    ~ReferenceBoardPlugin() override;
};

#endif // REFERENCEBOARD_PLUGIN_H
