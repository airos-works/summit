// Summit for KDE: why a preference does not take what was typed (#839).
#pragma once

#include <string>

class QLabel;
class QLineEdit;

namespace summit::kde {

// Shows the sentence under the field (in the label, or in a row of the field's
// form layout) and has a screen reader say it, each time; nothing (empty) or
// typing on takes it away. True: refused.
bool refuse(QLineEdit* field, const std::string& why, QLabel* label = nullptr);

} // namespace summit::kde
