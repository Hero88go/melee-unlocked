// Slippi account -> matchmaking service -> game peer handoff.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "slippi_net.h"
#include "slippi_address.h"
#include "slippi_version.h"
#include "slippi_agent_lock.h"
#include <enet/enet.h>
#include <stdexcept>

namespace mu_ios {
class SlippiSearch {
    using Ticket = slippi::Matchmaking::ParsedTicket;
    std::unique_ptr<slippi::mm_service::Session> session;
    std::string uid;
    uint16_t port = 0;
public:
    // Supply only network observations and search settings. Player credentials
    // always come from the explicit Keychain grant, never from an endpoint.
    struct Options {
        uint8_t mode = 2;
        uint16_t port = 0;
        std::vector<uint8_t> opponent;
        std::string lan;
        slippi::mm_service::StunObservation observations[2]{};
        std::string verifiedVersion;
#ifdef MU_TEST_LOOPBACK
        uint16_t localServicePort = 0;
#endif
    };
    explicit SlippiSearch(const Options& options) {
        using namespace slippi;
        if (agent_lock::blocked(agent_lock::Operation::Matchmaking))
            throw std::runtime_error(agent_lock::refusal);
        auto user = User::GrantedSlippiUser("");
        if (!user) throw std::runtime_error("Import your Slippi account before searching.");
        const auto me = user->GetUserInfo();
        if (!release_version_valid(options.verifiedVersion) ||
            version_newer(options.verifiedVersion, SLIPPI_SEMVER))
            throw std::runtime_error("Check the Slippi version before matchmaking.");
        if (options.mode < 1 || options.mode > 4 || !options.port ||
            options.opponent.size()>18 || (options.mode==2 && options.opponent.empty()))
            throw std::runtime_error("Invalid Slippi search settings.");
        uid = me.uid;
        port = options.port;
        mm_service::Request req;
        req.uid = uid;
        req.play_key = me.play_key;
        req.display_name = me.display_name;
        req.connect_code_self = me.connect_code;
        req.app_version = SLIPPI_SEMVER;
        req.mode = options.mode;
        req.connect_code = options.opponent;
        req.netplay_port = port;
        req.lan_addr = options.lan;
        std::copy_n(options.observations, 2, req.stun);
#ifdef MU_TEST_LOOPBACK
        if (!options.localServicePort) throw std::runtime_error("Missing test server");
        const std::string endpoint = "ws://127.0.0.1:" + std::to_string(options.localServicePort) + "/v1/queue";
#else
        const std::string endpoint = "wss://matchmaking.slippi.gg/v1/queue";
#endif
        session = std::make_unique<mm_service::Session>(std::move(req), endpoint);
    }
    auto state() const { return session->state(); }
    void cancel() { session->cancel(); }
    std::string error() const { return session->error_message(); }
    std::unique_ptr<slippi::NetplayClient> connect(Ticket& result) {
        using namespace slippi;
        if (agent_lock::blocked(agent_lock::Operation::PeerConnect))
            throw std::runtime_error(agent_lock::refusal);
        std::string text;
        if (!session->take_result_json(&text)) return {};
        auto ticket = Matchmaking::ParseTicket(text);
        auto current = User::GrantedSlippiUser("");
        if (!current || current->GetUserInfo().uid != uid)
            throw std::runtime_error("Slippi account changed during matchmaking.");
        if (!ticket.ok || ticket.match_id.empty() || ticket.remote_ips.size()+1 != ticket.players.size())
            throw std::runtime_error("Invalid Slippi match.");
        int locals = 0;
        for (const auto& player : ticket.players) {
            if (player.port == ticket.local_player_index+1 && player.uid == uid) ++locals;
        }
        if (locals != 1) throw std::runtime_error("Match assigned to another player.");
        std::vector<std::string> addresses;
        std::vector<uint16_t> ports;
        for (const auto& address : ticket.remote_ips) {
            ENetAddress parsed{};
            if (!public_endpoint(address,parsed)) throw std::runtime_error("Invalid peer address.");
            addresses.push_back(address.substr(0,address.find(':')));
            ports.push_back(parsed.port);
        }
        if (!enet_ready()) throw std::runtime_error("Unable to initialize netplay.");
        auto peer = std::make_unique<NetplayClient>(addresses, ports, uint8_t(ports.size()), port,
            ticket.is_host, uint8_t(ticket.local_player_index), false, ticket.public_fallbacks);
        result = std::move(ticket);
        return peer;
    }
};
} // namespace mu_ios
