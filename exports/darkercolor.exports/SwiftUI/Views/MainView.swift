import SwiftUI

struct MainView: View {
    var body: some View {
        ZStack {
            Image("Background")
                .resizable()
                .aspectRatio(contentMode: .fit)
                .frame(width: 200.0, height: 200.0)
                .position(x: 100.0, y: 100.0)
            Image("Base")
                .resizable()
                .aspectRatio(contentMode: .fit)
                .frame(width: 200.0, height: 200.0)
                .position(x: 100.0, y: 100.0)
            Image("a95e12d1e862e67b")
                .resizable()
                .aspectRatio(contentMode: .fit)
                .frame(width: 200.0, height: 200.0)
                .position(x: 100.0, y: 100.0)
        }
        .frame(width: 200.0, height: 200.0)
    }
}

#Preview {
    MainView()
}
