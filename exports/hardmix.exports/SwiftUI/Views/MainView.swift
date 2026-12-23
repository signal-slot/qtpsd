import SwiftUI

struct MainView: View {
    var body: some View {
        ZStack {
            Image("Background")
                .resizable()
                .aspectRatio(contentMode: .fit)
                .frame(width: 200.0, height: 200.0)
                .position(x: 100.0, y: 100.0)
            Image("da2158899ad3ed59")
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
