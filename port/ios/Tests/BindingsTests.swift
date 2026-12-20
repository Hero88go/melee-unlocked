// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation
@main
struct Tests {
    static func main() async throws {
        try await testYouGame()
        let account = Data(#"{"uid":"fixture","connectCode":"TEST#1","playKey":"fixture-only","displayName":"Player"}"#.utf8)
        let slippi = try SlippiProfile.decode(account)
        assert(slippi.connectCode == "TEST#1")
        for bad in [Data(#"{"uid":"fixture","connectCode":"TEST#1"}"#.utf8),
                    Data(repeating: 0, count: SlippiProfile.maximumSize + 1)] {
            do {
                _ = try SlippiProfile.decode(bad)
                fatalError("invalid Slippi account accepted")
            } catch SlippiProfile.Failure.invalid { }
        }
        let updated = try await SlippiPublicProfile.refresh(slippi) { url in
            assert(url.absoluteString == "https://users-rest-dot-slippi.uc.r.appspot.com/user/fixture")
            return (Data(#"{"displayName":"Updated","connectCode":"TEST#2"}"#.utf8), 200)
        }
        assert(updated.connectCode == "TEST#2" && updated.compatibility == 0)
        assert(mu_ios_slippi_version("3.7.0") == 1)
        assert(mu_ios_slippi_version("3.7.1") == -1)
        assert(mu_ios_slippi_version("3.6.10") == 1)
        assert(mu_ios_slippi_version("3.bad") == 0)
        print("PASS  Slippi account file validation and public profile refresh")
        var s = Sample()
        var p = Profile()
        s[.light] = 1
        assert(p.translate(s).button == 0 && p.translate(s).trigger_r == 89)
        s[.r] = 0.71
        assert(p.translate(s).trigger_r == 181 && p.translate(s).button == 0)
        s[.r] = 0.9
        assert(p.translate(s).button == 32)
        s = Sample()
        s[.a] = 1
        p.assign(.a,to:.b)
        assert(p.translate(s).button == 512 && p.targets[1] == .a)
        p.assign(.a,to:.none)
        assert(p.translate(s).button == 0)
        p.assign(.b,to:.b)
        p.assign(.b,to:.x)
        assert(p.targets[2] == .b && Set(p.targets).count == p.targets.count)
        s.x = 1
        s.cy = -1
        p.swapSticks = true
        assert(p.translate(s).stick_y == -80 && p.translate(s).sub_x == 80)
        let decoded = try JSONDecoder().decode(Profile.self, from: JSONEncoder().encode(p))
        assert(decoded == p)
        var seats = Seats()
        for id in ["A","B","C","D","E"] { seats.connect(id) }
        assert(seats.ids == ["D","A","B","C"])
        seats.move(Seats.touch,to:0)
        seats.move("A",to:2)
        assert(seats.ids == [Seats.touch,"B","A","C"])
        seats.disconnect("B")
        assert(seats.ids[1] == nil)
        seats.connect("B",preferred:1)
        assert(seats.ids[1] == "B")
        seats.move(nil,to:2)
        seats.move("C",to:5)
        assert(seats.ids == [Seats.touch,"B",nil,"C"])
        let file = URL(fileURLWithPath:CommandLine.arguments[1])
        let disc = try Disc.check(file,mount:false)
        assert(disc.files == 2 && disc.tracks == 1)
        let dest = file.deletingLastPathComponent().appendingPathComponent("previous.iso")
        let original = Data("earlier selection".utf8)
        try original.write(to:dest)
        do {
            _ = try Disc.install(from:dest,to:dest) { _ in }
            fatalError("bad disc replaced the previous import")
        } catch is Disc.Failure { }
        let unchanged = try Data(contentsOf:dest)
        assert(unchanged == original)
        if ProcessInfo.processInfo.environment["MU_TEST_FULL_IMPORT"] == "1" {
            let copy = try Disc.install(from:file,to:dest) { _ in }
            assert(copy.tracks == 1 && copy.banner?.first == 255)
            let mounted = try Disc.check(dest,mount:true)
            assert(mounted == copy)
            mu_ios_unmount()
            print("PASS  full-size synthetic import, atomic replacement, remount and GX texture")
        }
        print("PASS  Swift profiles, pressure, remapping, local players and invalid replacement")
    }
}
