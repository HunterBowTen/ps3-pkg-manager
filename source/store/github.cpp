#include "store/github.h"

#include "core/log.h"
#include "core/text.h"
#include "net/client.h"
#include "store/endpoints.h"

namespace store::github {

std::string version_of_tag(const std::string& tag) {
    return !tag.empty() && (tag[0] == 'v' || tag[0] == 'V') ? tag.substr(1) : tag;
}

bool parse_release(const std::string& json, Release& out) {
    bool ok = false;
    out = Release{};
    out.json = lib::Json::parse(json, &ok);
    if (!ok || !out.json.is_object()) return false;
    const lib::Json& j = out.json;
    out.tag = j["tag_name"].str();
    out.version = version_of_tag(out.tag);
    out.published_at = j["published_at"].str();
    out.draft = j["draft"].boolean();
    out.prerelease = j["prerelease"].boolean();
    for (const lib::Json& a : j["assets"].items()) {
        Asset asset;
        asset.name = a["name"].str();
        asset.api_url = a["url"].str();
        asset.download_url = a["browser_download_url"].str();
        const int64_t size = a["size"].integer(0);
        asset.size = size > 0 ? (uint64_t)size : 0;
        const std::string digest = a["digest"].str();
        if (lib::starts_with(digest, "sha256:")) asset.sha256 = digest.substr(7);
        out.assets.push_back(std::move(asset));
    }
    return !out.tag.empty();
}

Answer latest_release(const std::string& repo) {
    Answer answer;
    lib::HttpRequest request = lib::make_request(lib::Fetch::Api, endpoints::github_latest_release(repo));
    request.headers.emplace_back("Accept", "application/vnd.github+json");
    request.headers.emplace_back("Cache-Control", "no-cache");
    answer.response = lib::http_request(request);
    const int status = answer.response.status;
    if (status == 404) answer.outcome = Outcome::NoRelease;
    else if (status == 403 || status == 429) answer.outcome = Outcome::Limited;
    else if (!answer.response.ok()) answer.outcome = Outcome::Failed;
    else if (!parse_release(answer.response.body, answer.release)) answer.outcome = Outcome::Invalid;
    else answer.outcome = Outcome::Found;
    if (answer.outcome != Outcome::Found)
        LOG("github: %s: no release (HTTP %d, %d attempts)", repo.c_str(), status, answer.response.attempts);
    return answer;
}

}
