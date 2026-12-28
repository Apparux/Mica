import Foundation
import IOSurface
import MicaOCRProtocol
import Vision

final class OCRService: NSObject, NSXPCListenerDelegate, MicaOCRServiceProtocol {
    private let state = DispatchQueue(label: "MicaOCRService.state")
    private var requests = [UInt64: VNRecognizeTextRequest]()
    private var idleExit: DispatchWorkItem?
    private var idleMs = MicaOCRInterface.idleTimeoutMs

    func listener(_ listener: NSXPCListener, shouldAcceptNewConnection connection: NSXPCConnection) -> Bool {
        connection.exportedInterface = MicaOCRInterface.make()
        connection.exportedObject = self
        connection.resume()
        return true
    }

    private func scheduleExit() {
        guard requests.isEmpty else { return }
        idleExit?.cancel()
        let work = DispatchWorkItem { exit(0) }
        idleExit = work
        state.asyncAfter(deadline: .now() + .milliseconds(idleMs), execute: work)
    }

    func ping(reply: @escaping (Int32) -> Void) {
        state.async {
            reply(getpid())
            self.scheduleExit()
        }
    }

    func cancel(requestID: UInt64) {
        state.async { self.requests[requestID]?.cancel() }
    }

    func recognize(requestID: UInt64, surface: IOSurface, width: Int, height: Int,
                   languages: [String], idleTimeoutMs: Int, reply: @escaping (Data?, String?) -> Void) {
        state.async {
            self.idleExit?.cancel()
            self.idleMs = idleTimeoutMs >= 500 ? idleTimeoutMs : MicaOCRInterface.idleTimeoutMs
            let request = VNRecognizeTextRequest()
            self.requests[requestID] = request
            DispatchQueue.global(qos: .userInitiated).async {
                let result = autoreleasepool {
                    Result { try VisionTextRecognizer.read(request, surface, width, height, languages) }
                }
                self.state.async {
                    self.requests.removeValue(forKey: requestID)
                    switch result {
                    case .success(let data): reply(data, nil)
                    case .failure(let error): reply(nil, error.localizedDescription)
                    }
                    self.scheduleExit()
                }
            }
        }
    }
}

let delegate = OCRService()
let listener = NSXPCListener.service()
listener.delegate = delegate
listener.resume()
