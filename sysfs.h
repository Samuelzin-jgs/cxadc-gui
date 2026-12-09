#pragma once
#include <QString>
#include <QStringList>
#include <QMap>

namespace Sysfs {

// Order of the parameters exposed by the driver in
// /sys/class/cxadc/cxadcN/device/parameters/
const QStringList &paramNames();

QStringList listCards();                       // "cxadc0", "cxadc1", ...
bool isValidCard(const QString &card);
QString paramPath(const QString &card, const QString &name);
bool readParam(const QString &card, const QString &name, int &value);
// Returns 0 on success, or errno.
int writeParam(const QString &card, const QString &name, int value);
bool canWrite(const QString &card);

// Writes several parameters at once as root via pkexec (one password prompt).
bool writeParamsPrivileged(const QString &card, const QMap<QString, int> &values, QString *err);

// Persistent udev rules (applied at every boot).
QString persistRulesPath();
bool savePersistent(const QString &card, const QMap<QString, int> &values, QString *err);
bool removePersistent(const QString &card, QString *err);

}
