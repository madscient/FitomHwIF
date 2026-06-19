#include "SPFMUart.h"
#include <boost/format.hpp>

CSPFMUart::CSPFMUart(const char* param) : port(nullptr), portName(param)
{
	port = new boost::asio::serial_port(io, param);
	// 通信設定 (1500000 bps, 8 data bits, no parity, one stop bit)
	port->set_option(boost::asio::serial_port_base::baud_rate(1500000));
	port->set_option(boost::asio::serial_port_base::character_size(8));
	port->set_option(boost::asio::serial_port_base::parity(boost::asio::serial_port_base::parity::none));
	port->set_option(boost::asio::serial_port_base::stop_bits(boost::asio::serial_port_base::stop_bits::one));
}

CSPFMUart::~CSPFMUart()
{
	if (port != nullptr && port->is_open()) {
		port->close();
	}
}

bool CSPFMUart::reset()
{
	boost::asio::write(*port, boost::asio::buffer(isLight ? "\0xfe" : "\0xff" ));
	boost::asio::streambuf response;
	boost::asio::read(*port, response, boost::asio::transfer_exactly(2));
	return std::string((const char*)response.data().data(), response.size()) == "OK";
}

void CSPFMUart::write(int sl, int addr, int data)
{
	uint8_t buf[3];
	buf[0] = (uint8_t)sl;
	buf[1] = (uint8_t)addr;
	buf[2] = (uint8_t)data;
	boost::asio::write(*port, boost::asio::buffer(buf, 3));
}

int CSPFMUart::read(int sl, int addr)
{
	return 0;
}

int CSPFMUart::Init()
{
	boost::asio::write(*port, boost::asio::buffer("\0xff"));
	boost::asio::streambuf response;
	boost::asio::read(*port, response, boost::asio::transfer_exactly(2));
	if (std::string((const char*)response.data().data(), response.size()) == "LT") {
		isLight = true;
		boost::asio::write(*port, boost::asio::buffer("\0xfe"));
		boost::asio::read(*port, response, boost::asio::transfer_exactly(2));
		if (std::string((const char*)response.data().data(), response.size()) == "OK") {
			return 0;
		}
	}
	if (std::string((const char*)response.data().data(), response.size()) == "OK") {
		isLight = false;
		return 0;
	}
	return -1;
}

std::string CSPFMUart::GetDesc()
{
	return (boost::format("SPFMUart (%1%)") % portName).str();
}