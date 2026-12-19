namespace TouchAssistant.Native;

// UI-dispatcher-only. A tray request can arrive while the center is hiding
// or releasing its native scope. The latest accepted destination wins.
internal enum CenterDestination { Exit, Center, Settings, Dial }
internal sealed class CenterNavigationTransition {
    internal bool Closing {get;private set;}
    internal bool Sealed {get;private set;}
    internal CenterDestination Destination {get;private set;}
    internal string? Feature {get;private set;}
    internal bool? DialVisible {get;private set;}
    internal bool Request(CenterDestination destination,string? feature=null){
        if(Sealed||destination==CenterDestination.Dial)return false;
        Destination=destination;Feature=destination==CenterDestination.Settings?feature:null;DialVisible=null;
        return true;
    }
    internal bool RequestDial(bool visible){
        if(Closing||Sealed)return false;
        Destination=CenterDestination.Dial;Feature=null;DialVisible=visible;return true;
    }
    internal bool BeginClose(){
        if(Closing||Sealed)return false;
        Closing=true;return true;
    }
    internal CenterDestination Complete(bool released){
        Sealed=true;
        if(!released){DialVisible=null;return CenterDestination.Exit;}
        return Destination;
    }
}