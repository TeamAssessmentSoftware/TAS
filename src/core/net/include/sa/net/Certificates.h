#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace sa::net {

const std::vector<std::string>& knownCertificateBundles();

std::optional<std::string> pickCertificateBundle(const char* environment,
                                                 const std::vector<std::string>& candidates,
                                                 const std::function<bool(const std::string&)>& exists);

std::optional<std::string> systemCertificateBundle();

} // namespace sa::net
