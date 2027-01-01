#pragma once
class QObject;

namespace kobalt::nickel {
// Call on Nickel's thread. Destroy the owner when the listener closes.
void protectBookTransfer(QObject *owner);
} // namespace kobalt::nickel
