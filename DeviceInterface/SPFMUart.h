#pragma once
#include <iostream>
#include <mutex>
#include <boost/asio.hpp>

class CSPFMUart
{
protected:
	boost::asio::io_context io;
	boost::asio::serial_port* port;
	std::mutex mtx;
	std::string portName;
	bool isLight;
public:
	CSPFMUart(const char* param);
	~CSPFMUart();
	int Init();
	void write(int sl, int addr, int data);
	int read(int sl, int addr);
	bool reset();
	std::string GetDesc();
};

