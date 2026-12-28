#pragma once
#include <QString>
#include <QVariantList>

// CAN sučelja iz `ip -details -json link`: name, up, state.
QVariantList canInterfaces();
