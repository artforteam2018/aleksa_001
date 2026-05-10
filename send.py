import serial
import sys
ser = serial.Serial()
ser.port = '/dev/cu.usbserial-130'
ser.baudrate = 9600
ser.dtr = False  # отключаем DTR — без перезагрузки
ser.open()
msg = ' '.join(sys.argv[1:]) if len(sys.argv) > 1 else input("Message: ")
ser.write((msg + '\n').encode())
ser.close()
print("Sent:", msg)