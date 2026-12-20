// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "slippi_input_reply.h"
#include "native_slippi_bridge.h"

namespace mu_ios {
// Called on the simulation thread after StartSlippiGame. A stalled frame
// retransmits existing input instead of queueing a second copy.
inline bool exchange(slippi::NetplayClient& peer, const uint8_t *tx, uint32_t size,
                     std::vector<uint8_t>& reply) {
    using namespace slippi;
    using namespace slippi::online;
    reply.clear();
    if (!command_payload_valid(CMD_ONLINE_INPUTS, tx, size)) return false;
    const bool partner = peer.SecondLocalPort() >= 0;
    // Native MU always sends the partner field, including in singles.
    if (partner && size != 36) return false;
    const int32_t frame = int32_t(bridge_detail::be32(tx));
    const int32_t finalized = int32_t(bridge_detail::be32(tx+4));
    const uint32_t checksum = bridge_detail::be32(tx+8);
    const int delay = tx[12];
    if (frame < 1 || frame > INT32_MAX - delay || finalized > frame || delay > ROLLBACK_MAX_FRAMES)
        return false;
    const int count = peer.RemotePortCount();
    if (count < 1 || count > input_reply::kRxbRemotes ||
        peer.GetSlippiConnectStatus() != NetplayClient::ConnectStatus::CONNECTED) {
        reply.push_back(3);
        return true;
    }
    peer.DropOldRemoteInputs(finalized);
    peer.FillDroppedPlayerInputs(frame);
    bool wait = false;
    for (int i=0; i<count; ++i) {
        if (peer.IsLocalVirtualPort(i)) continue;
        auto pad = peer.GetSlippiRemotePad(i, ROLLBACK_MAX_FRAMES);
        if (pad->is_disconnected && pad->despawn_frame) continue;
        if (pad->latest_frame < frame - ROLLBACK_MAX_FRAMES ||
            (frame == 2 && pad->latest_frame < 1)) wait = true;
    }
    if (wait) peer.SendSlippiPad(nullptr);
    else {
        if (frame == 1) for (int i=1; i<=delay; ++i)
            peer.SendSlippiPad(std::make_unique<Pad>(i), partner ? std::make_unique<Pad>(i) : nullptr);
        peer.SendSlippiPad(std::make_unique<Pad>(frame+delay, finalized, checksum, tx+13),
            partner ? std::make_unique<Pad>(frame+delay, finalized, checksum, tx+27) : nullptr);
    }
    std::unique_ptr<RemotePadOutput> pads[REMOTE_PLAYER_MAX];
    int32_t latest[REMOTE_PLAYER_MAX]{};
    int32_t newest = INT32_MIN;
    uint32_t checkFrame = 0, checkValue = 0;
    for (int i=0; i<count; ++i) {
        pads[i] = peer.GetSlippiRemotePad(i, ROLLBACK_MAX_FRAMES, frame);
        const auto& pad = *pads[i];
        if (!pad.is_disconnected && pad.latest_frame > newest) {
            newest = pad.latest_frame;
            checkFrame = uint32_t(pad.checksum_frame);
            checkValue = pad.checksum;
        }
    }
    reply.push_back(wait ? 2 : 1);
    reply.push_back(uint8_t(count));
    input_reply::append(reply, frame, uint8_t(count), pads, checkFrame, checkValue, false, latest);
    return reply.size() == input_reply::fixed_size;
}
} // namespace mu_ios
