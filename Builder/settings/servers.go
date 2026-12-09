package settings

// ServerPreset holds the online settings written to settings.ini
// (server -> online_server, register -> online_register, account -> online_account, boss -> online_boss,
// nncs1/nncs2 -> online_nncs1/online_nncs2).
type ServerPreset struct {
	Name     string
	Server   string
	Register string
	Account  string
	Boss     string
	Nncs1    string
	Nncs2    string
}

// ProjectServer is the only server the Builds can use: the build is not authenticated on other servers.
var ProjectServer = ServerPreset{
	Name:     "Splatoon VR server",
	Server:   "92.4.210.35:60000",
	Register: "https://splatoonvr.duckdns.org/register",
	Nncs1:    "92.4.210.35",
	Nncs2:    "92.4.211.119",
}

// ApplyProjectServer forces the project server into the configuration, replacing any other one
// (for example one read back from an old settings.ini).
func (c *Configuration) ApplyProjectServer() {
	p := ProjectServer
	c.OnlineServer, c.OnlineRegister, c.OnlineAccount, c.OnlineBoss = p.Server, p.Register, p.Account, p.Boss
	c.OnlineNncs1, c.OnlineNncs2 = p.Nncs1, p.Nncs2
}
