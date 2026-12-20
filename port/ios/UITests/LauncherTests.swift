import XCTest

final class LauncherTests: XCTestCase {
    private let app = XCUIApplication()
    override func setUpWithError() throws {
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .portrait
        app.launch()
    }
    override func tearDownWithError() throws {
        XCUIDevice.shared.orientation = .portrait
    }
    private func tap(_ name: String) {
        let button = app.buttons[name].firstMatch
        XCTAssertTrue(button.waitForExistence(timeout:8),name)
        button.tap()
    }
    func testDeck() {
        XCTAssertTrue(app.staticTexts["MOBILE"].waitForExistence(timeout:10))
        let launcher = XCTAttachment(screenshot:XCUIScreen.main.screenshot())
        launcher.name = "MU launcher"
        launcher.lifetime = .keepAlways
        add(launcher)
        tap("Test controls")
        XCTAssertTrue(app.buttons["Edit layout"].waitForExistence(timeout:8))
        XCUIDevice.shared.orientation = .landscapeLeft
        let a = app.descendants(matching:.any)["key.A"].firstMatch
        XCTAssertTrue(a.waitForExistence(timeout:5))
        XCTAssertTrue(a.isHittable)
        a.press(forDuration:0.35)
        let readout = app.staticTexts["pad.last"]
        XCTAssertTrue(readout.waitForExistence(timeout:4))
        XCTAssertTrue(readout.label.contains("Last A"),readout.label)
        let screen = XCTAttachment(screenshot:XCUIScreen.main.screenshot())
        screen.name = "Touch deck"
        screen.lifetime = .keepAlways
        add(screen)
        tap("Edit layout")
        let here = a.coordinate(withNormalizedOffset:CGVector(dx:0.5,dy:0.5))
        let before = a.frame.midX
        here.press(forDuration:0.3,thenDragTo:here.withOffset(CGVector(dx:-25,dy:0)))
        XCTAssertLessThan(a.frame.midX,before-10)
        tap("Reset")
        tap("Done")
        tap("Close")
        XCTAssertTrue(app.buttons["play.local"].exists || app.buttons["Choose ISO"].waitForExistence(timeout:5))
    }
    func testSlippiImportMenu() {
        tap("Slippi account")
        tap("Import Slippi account")
        tap("Cancel")
        XCTAssertTrue(app.buttons["Import Slippi account"].waitForExistence(timeout:8))
    }

    func testMenus() {
        tap("Controllers")
        tap("Touch")
        XCTAssertTrue(app.staticTexts["Swap sticks"].waitForExistence(timeout:5) ||
                      app.switches["Swap sticks"].exists)
        app.navigationBars.buttons.firstMatch.tap()
        app.navigationBars.buttons.firstMatch.tap()
        tap("YouGame lobby")
        XCTAssertTrue(app.buttons["Sign in to YouGame"].waitForExistence(timeout:5))
    }
    func testImporter() {
        if app.buttons["play.local"].exists { tap("Manage disc"); tap("Replace ISO") }
        else { tap("Choose ISO") }
        XCTAssertTrue(app.buttons["Cancel"].waitForExistence(timeout:8))
        app.buttons["Cancel"].tap()
        XCTAssertTrue(app.buttons["play.local"].exists || app.buttons["Choose ISO"].waitForExistence(timeout:5))
    }
}

// Optional integration test on the publisher's private, already mounted ISO.
final class LocalGameTests: XCTestCase {
    func testDirectSetup() throws {
        let app = XCUIApplication()
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .portrait
        app.launch()
        try XCTSkipUnless(app.buttons["play.local"].waitForExistence(timeout:8), "No mounted test disc")
        let direct=app.buttons["direct.open"]
        if !direct.isHittable { app.swipeUp() }
        XCTAssertTrue(direct.waitForExistence(timeout:6))
        direct.tap()
        let field=app.textFields["direct.code"]
        XCTAssertTrue(field.waitForExistence(timeout:6))
        XCTAssertFalse(app.buttons["Find opponent"].isEnabled)
        field.tap()
        field.typeText("PHONE#2")
        XCTAssertTrue(app.buttons["Find opponent"].isEnabled)
        app.buttons["YouGame"].tap()
        XCTAssertFalse(app.buttons["Find opponent"].isEnabled)
        let stage=app.descendants(matching:.any)["direct.stage"].firstMatch
        XCTAssertTrue(stage.waitForExistence(timeout:4))
        XCTAssertTrue(stage.label.contains("Player 1 chooses"))
    }
    func testPrivateGame() throws {
        try XCTSkipUnless(ProcessInfo.processInfo.environment["MU_TEST_PRIVATE"]=="loopback", "Requires private simulator peer")
        let app=XCUIApplication()
        app.launchEnvironment["MU_TEST_PRIVATE"]="loopback"
        app.launchEnvironment["MU_TEST_INPUT"]=try XCTUnwrap(ProcessInfo.processInfo.environment["MU_MENU_SCRIPT"])
        continueAfterFailure=false
        XCUIDevice.shared.orientation = .portrait
        app.launch()
        let direct=app.buttons["direct.open"]
        XCTAssertTrue(app.buttons["play.local"].waitForExistence(timeout:10))
        if !direct.isHittable { app.swipeUp() }
        direct.tap()
        let field=app.textFields["direct.code"]
        XCTAssertTrue(field.waitForExistence(timeout:6))
        field.tap()
        field.typeText("SIM#2")
        let find=app.buttons["Find opponent"]
        if !find.isHittable { app.swipeUp() }
        find.tap()
        XCTAssertTrue(app.buttons["Cancel search"].waitForExistence(timeout:6))
        print("MU_PRIVATE_START")
        let status=app.staticTexts["direct.status"]
        XCTAssertTrue(app.buttons["game.pause"].waitForExistence(timeout:14))
        let pad=app.descendants(matching:.any)["key.A"].firstMatch
        XCTAssertTrue(pad.waitForExistence(timeout:8))
        pad.press(forDuration:0.25)
        for name in ["Character select","Stage select","Direct game"] {
            Thread.sleep(forTimeInterval:4)
            let image=XCTAttachment(screenshot:XCUIScreen.main.screenshot())
            image.name=name
            image.lifetime = .keepAlways
            add(image)
        }
        XCTAssertTrue(status.waitForExistence(timeout:80))
        XCTAssertTrue(["You won","Opponent won","Draw"].contains(status.label),status.label)
        print("MU_PRIVATE_FINISH",status.label)
    }
    func testPlayStopAndRestart() throws {
        let app = XCUIApplication()
        continueAfterFailure = false
        XCUIDevice.shared.orientation = .portrait
        app.launch()
        let play = app.buttons["play.local"]
        try XCTSkipUnless(play.waitForExistence(timeout:8), "No mounted test disc")
        for _ in 0..<2 {
            play.tap()
            let pause=app.buttons["game.pause"]
            XCTAssertTrue(pause.waitForExistence(timeout:12))
            let a=app.descendants(matching:.any)["key.A"].firstMatch
            XCTAssertTrue(a.waitForExistence(timeout:10))
            a.press(forDuration:0.4)
            let start=app.descendants(matching:.any)["key.Start"].firstMatch
            start.press(forDuration:0.25)
            pause.tap()
            let resume=app.buttons["Resume"]
            XCTAssertTrue(resume.waitForExistence(timeout:8))
            resume.tap()
            pause.tap()
            let leave=app.buttons["Return to launcher"]
            XCTAssertTrue(leave.waitForExistence(timeout:8))
            leave.tap()
            XCTAssertTrue(play.waitForExistence(timeout:15))
        }
        XCTAssertTrue(app.buttons["Slippi replays"].waitForExistence(timeout:5))
    }
}

/// Requires internet access. No player credentials or queue enrollment.
final class SlippiServiceTests: XCTestCase {
    func testConnection() throws {
        try XCTSkipUnless(ProcessInfo.processInfo.environment["MU_LIVE_TESTS"] == "1")
        let app = XCUIApplication()
        XCUIDevice.shared.orientation = .portrait
        app.launch()
        let account = app.buttons["Slippi account"]
        XCTAssertTrue(account.waitForExistence(timeout: 10))
        account.tap()
        let check = app.buttons["Check Slippi connection"]
        XCTAssertTrue(check.waitForExistence(timeout: 8))
        if !check.isHittable { app.swipeUp() }
        check.tap()
        XCTAssertTrue(app.staticTexts["Slippi service reachable"].waitForExistence(timeout: 20))
    }
}

final class AccountIntegrationTests: XCTestCase {
    func testNativeGrant() throws {
        #if targetEnvironment(simulator)
        let app = XCUIApplication()
        app.launchEnvironment["MU_TEST_ACCOUNT"] = "synthetic"
        app.launch()
        let account = app.buttons["Slippi account"]
        XCTAssertTrue(account.waitForExistence(timeout: 10))
        account.tap()
        // Stop before interacting with a removal control unless this is the
        // dedicated test profile.
        guard app.staticTexts["SIM#1"].waitForExistence(timeout: 10) else {
            XCTFail("Missing isolated synthetic account")
            return
        }
        XCTAssertTrue(app.staticTexts["Account loaded by MU"].waitForExistence(timeout: 8))
        app.buttons["Remove account from this iPhone"].tap()
        XCTAssertTrue(app.buttons["Import Slippi account"].waitForExistence(timeout: 5))
        XCTAssertFalse(app.staticTexts["Account loaded by MU"].exists)
        #endif
    }

    func testYouGameDevicePrompt() throws {
        try XCTSkipUnless(ProcessInfo.processInfo.environment["MU_LIVE_TESTS"] == "1")
        let app = XCUIApplication()
        app.launch()
        let lobby = app.buttons["YouGame lobby"]
        XCTAssertTrue(lobby.waitForExistence(timeout: 10))
        lobby.tap()
        let login = app.buttons["Sign in to YouGame"]
        try XCTSkipUnless(login.waitForExistence(timeout: 8), "Needs a signed-out test installation")
        login.tap()
        let approve = app.descendants(matching: .any)["Open YouGame on this iPhone"].firstMatch
        XCTAssertTrue(approve.waitForExistence(timeout: 25))
        app.buttons["Cancel"].tap()
        XCTAssertTrue(login.waitForExistence(timeout: 5))
    }
}

final class DisplayTests: XCTestCase {
    @MainActor
    func testGameLayout() throws {
        let app=XCUIApplication()
        let device=XCUIDevice.shared
        let hinge=device.hinge
        let initialAngle=hinge?.angle
        defer {
            if let angle=initialAngle { hinge?.angle=angle }
            device.orientation = .portrait
        }
        hinge?.angle = .pi
        device.orientation = .portrait
        app.launch()
        let play=app.buttons["play.local"]
        try XCTSkipUnless(play.waitForExistence(timeout:8),"Mount the private disc first")
        play.tap()
        let pause=app.buttons["game.pause"]
        let key=app.descendants(matching:.any)["key.A"].firstMatch
        let screen=app.descendants(matching:.any)["game.display"].firstMatch
        func capture(_ name:String) {
            Thread.sleep(forTimeInterval:1.3)
            let shot=XCTAttachment(screenshot:XCUIScreen.main.screenshot())
            shot.name=name
            shot.lifetime = .keepAlways
            add(shot)
            print("MU_DISPLAY",name,app.frame,screen.frame,key.exists ? key.frame : .zero)
        }
        func openOptions() {
            if !app.buttons["Resume"].exists {
                XCTAssertTrue(pause.isHittable)
                pause.tap()
            }
            XCTAssertTrue(app.buttons["Resume"].waitForExistence(timeout:4))
        }
        let toggle=app.switches["game.hideTouch"].firstMatch
        XCTAssertTrue(pause.waitForExistence(timeout:10))
        openOptions()
        app.buttons["Auto"].tap()
        if toggle.value as? String == "1" {
            toggle.coordinate(withNormalizedOffset:CGVector(dx:0.92,dy:0.5)).tap()
        }
        app.buttons["Resume"].tap()
        XCTAssertTrue(screen.waitForExistence(timeout:4))
        XCTAssertTrue(key.waitForExistence(timeout:4))
        if hinge != nil { hinge?.angle = .pi/2 }
        capture("Portrait")
        if hinge != nil {
            XCTAssertLessThanOrEqual(screen.frame.maxX,key.frame.minX)
        } else {
            XCTAssertLessThanOrEqual(screen.frame.maxY,key.frame.minY)
        }
        device.orientation = .landscapeLeft
        capture("Landscape")
        if let hinge {
            XCTAssertLessThanOrEqual(screen.frame.maxY,app.descendants(matching:.any)["key.Start"].firstMatch.frame.minY)
            hinge.angle = .pi
            capture("Unfolded")
        }
        openOptions()
        app.buttons["Full screen"].tap()
        toggle.coordinate(withNormalizedOffset:CGVector(dx:0.92,dy:0.5)).tap()
        capture("Options")
        app.buttons["Resume"].tap()
        capture("Full screen")
        XCTAssertFalse(key.exists)
        XCTAssertEqual(screen.frame.width/screen.frame.height,4.0/3,accuracy:0.015)
        XCTAssertGreaterThan(screen.frame.height,min(app.frame.width*0.75,app.frame.height)*0.92)
        openOptions()
        app.buttons["Stacked"].tap()
        toggle.coordinate(withNormalizedOffset:CGVector(dx:0.92,dy:0.5)).tap()
        app.buttons["Resume"].tap()
        XCTAssertTrue(key.waitForExistence(timeout:4))
        capture("Stacked")
        XCTAssertLessThanOrEqual(screen.frame.maxY,app.descendants(matching:.any)["key.Start"].firstMatch.frame.minY)
        XCTAssertTrue(key.isHittable)
        key.tap()
        openOptions()
        app.buttons["Auto"].tap()
        app.buttons["Resume"].tap()
        device.orientation = .portrait
        if let hinge {
            hinge.angle=0
            capture("Outer")
            hinge.angle = .pi/2
            device.orientation = .landscapeLeft
            capture("Reopened")
            XCTAssertLessThanOrEqual(screen.frame.maxY,key.frame.minY)
        }
        openOptions()
        app.buttons["Return to launcher"].tap()
        XCTAssertTrue(play.waitForExistence(timeout:12))
    }
}
