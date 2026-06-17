#include "SPFMUart.h"


CSPFMUart::CSPFMUart(const char* param) : port(nullptr)
{
	port = new boost::asio::serial_port(io, param);
	// ’ÊMÝ’è (1500000 bps, 8 data bits, no parity, one stop bit)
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

int CSPFMUart::Init()
{
	int ret = -1;
	uint8_t command;
	command = 0xff;	//Inquiry
	port->write_some(boost::asio::const_buffer((const void*)&command, sizeof(uint8_t)));
	io.run();

	serialPutchar(hUart, 0xff);	//Inqury
	while (!serialDataAvail(hUart));
	res[0] = serialGetchar(hUart);
	res[1] = serialGetchar(hUart);
	if (res[0] == 'L' && res[1] == 'T') {
		serialPutchar(hUart, 0xfe);	//Reset
		while (!serialDataAvail(hUart));
		res[0] = serialGetchar(hUart);
		res[1] = serialGetchar(hUart);
		if (res[0] == 'O' && res[1] == 'K') {
			ret = 0;
		}
	}
	return ret;
}

void CSPFMUart::write(int sl, int addr, int data)
{
	serialPutchar(hUart, sl);
	serialPutchar(hUart, addr);
	serialPutchar(hUart, data);
	serialFlush(hUart);
}

int CSPFMUart::read(int sl, int addr)
{
	return 0;
}
