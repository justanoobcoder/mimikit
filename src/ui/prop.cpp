// The members of the usual Props, which widgets.hpp declares as held by the library.

#include "mimikit/prop.hpp"

#include <string>
#include <vector>

#include "mimikit/color.hpp"
#include "mimikit/image.hpp"
#include "mimikit/widgets.hpp"

namespace mimikit {

template class Prop<bool>;
template class Prop<std::string>;
template class Prop<ImageSource>;
template class Prop<ScrollbarMode>;
template class Prop<ThemedColor>;
template class Prop<std::optional<float>>;
template class Prop<Borders>;
template class Prop<std::vector<TextPart>>;

}  // namespace mimikit
