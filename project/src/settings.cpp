#include "settings.h"

namespace nplus {

NPlusSettings& Settings() {
  static NPlusSettings settings;
  return settings;
}

}  // namespace nplus
